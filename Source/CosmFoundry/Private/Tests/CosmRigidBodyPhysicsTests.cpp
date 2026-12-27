// Rigid-body physics acceptance tests for the rotating equatorial surface:
//  - RCS translation keys on the stock CF25R Pathfinder (full stack and lander),
//  - staging a full stack on the pad must not inject contact energy,
//  - a four-leg pod dropped onto rotating equatorial terrain must settle without
//    endless bounce while friction removes its surface-relative horizontal speed.

#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmBodyRotation.h"
#include "CosmContentCatalog.h"
#include "CosmFlightSurface.h"
#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlanetActor.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmRcs.h"
#include "CosmTimeSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselPartCatalog.h"
#include "CosmVesselTypes.h"
#include "EngineUtils.h"

using namespace CosmGameplayTest;

namespace
{
	bool LaunchCF25R(FAutomationTestBase& Test, ACosmPlayerController& Controller, AVessel*& OutShip)
	{
		UWorld& World = *Controller.GetWorld();
		UCosmVabSubsystem* Vab = World.GetSubsystem<UCosmVabSubsystem>();
		const UCosmContentCatalog* Content = UCosmContentCatalog::Get(Controller);
		if (!Test.TestNotNull(TEXT("VAB subsystem"), Vab)
			|| !Test.TestNotNull(TEXT("Content catalog"), Content)
			|| !Test.TestTrue(TEXT("Equator base"), Vab->HasHangar() || Vab->PlaceSunlitEquatorBase())
			|| !Test.TestTrue(TEXT("Enter the normal VAB"), Vab->EnterVab(&Controller))
			|| !Test.TestTrue(TEXT("Load the CF25R Pathfinder"),
				Vab->LoadCatalogCraft(FName(TEXT("cosmfoundry.base:cf25_pathfinder")))))
		{
			return false;
		}
		Vab->StartLaunch();
		OutShip = Cast<AVessel>(Controller.GetPawn());
		return Test.TestNotNull(TEXT("CF25R Pathfinder on pad"), OutShip);
	}

	bool InstallFourLegPod(FAutomationTestBase& Test, AVessel& Ship)
	{
		auto* Craft = NewObject<UVesselDefinition>(&Ship);
		for (int32 I = 0; I < 5; ++I)
		{
			auto& Mount = Craft->Parts.AddDefaulted_GetRef();
			Mount.Part = CosmPartCatalog::CreatePart(Craft, I == 0 ? FName(TEXT("lander_can")) : FName(TEXT("landing_leg")));
			if (!Test.TestNotNull(TEXT("Stock part"), Mount.Part.Get())) { return false; }
			const FVector Offset = I == 0 ? FVector::ZeroVector :
				FVector(I & 1 ? 99 : -99, I <= 2 ? 99 : -99, -100);
			Mount.RelTransform = FTransform(FQuat::Identity, Offset, Mount.Part->GetVisualScaleM());
		}
		Ship.ApplyCraftDefinition(Craft);
		return Ship.GetLegTipsLocalM().Num() == 4;
	}

	FString DescribeCraftGeometry(const AVessel& Ship)
	{
		double MinZ = TNumericLimits<double>::Max();
		double MaxZ = -TNumericLimits<double>::Max();
		if (const UVesselDefinition* Def = Ship.GetVesselDefinition())
		{
			for (const FCosmVesselPartInstance& Inst : Def->Parts)
			{
				if (!Inst.Part || Inst.Stage < Ship.GetCurrentStage()) { continue; }
				const double Z = Inst.RelTransform.GetLocation().Z * 0.01;
				MinZ = FMath::Min(MinZ, Z);
				MaxZ = FMath::Max(MaxZ, Z);
			}
		}
		return FString::Printf(
			TEXT("stage=%d parts=%d mass=%.0f clear=%.2f reach=%.2f seat=%.2f com=(%.2f,%.2f,%.2f) partZ=[%.2f..%.2f] legs=%d"),
			Ship.GetCurrentStage(), Ship.GetStats().PartCount, Ship.GetWetMassKg(),
			Ship.GetGroundContactClearanceM(), Ship.GetGroundContactReachM(),
			Ship.GetGroundContactSeatReachM(),
			Ship.GetCenterOfMassLocalM().X, Ship.GetCenterOfMassLocalM().Y, Ship.GetCenterOfMassLocalM().Z,
			MinZ, MaxZ, Ship.GetLegTipsLocalM().Num());
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRigidBodyRcsKeysTest,
	"CosmFoundry.Flight.RigidBody.RcsKeysCF25R",
	GameplayFlags)

bool FCosmRigidBodyRcsKeysTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		FCosmBodyHandle Body;
		TWeakObjectPtr<AVessel> Ship;
		FVector StartVel = FVector::ZeroVector;
		FVector AxisWorld = FVector::UpVector;
		FQuat StartAttitude = FQuat::Identity;
		double StartSec = 0.0;
		int32 Phase = 0;
		bool bSawInput = false;
		bool bSawFiring = false;
		bool bSawChaos = false;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("launch the CF25R Pathfinder and inspect its RCS"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = nullptr;
		if (!LaunchCF25R(*this, Controller, Ship)) { return true; }
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		State->Ship = Ship;
		State->Body = Home.Handle;
		Controller.CosmWarp(0);
		AddInfo(FString::Printf(TEXT("RCS probe launch: %s"), *DescribeCraftGeometry(*Ship)));
		AddInfo(FString::Printf(TEXT("RCS probe hardware: HasRcs=%d enabled=%d power=%d canOperate=%d fuel=%.0f stageFuel=%s"),
			Ship->HasRcs() ? 1 : 0, Ship->IsRcsEnabled() ? 1 : 0,
			Ship->HasElectricalPower() ? 1 : 0, Ship->CanOperateAfterDamage() ? 1 : 0,
			Ship->GetFuelKg(), *FString::JoinBy(Ship->GetStageFuelKgArray(), TEXT(","),
				[](double V) { return FString::Printf(TEXT("%.0f"), V); })));
		for (const FVector& Dir : {FVector::ForwardVector, -FVector::ForwardVector,
			FVector::RightVector, -FVector::RightVector, FVector::UpVector, -FVector::UpVector})
		{
			AddInfo(FString::Printf(TEXT("RCS authority local %s = %.5f m/s2"),
				*Dir.ToString(), Ship->GetRcsAuthority(Dir)));
		}
		TestTrue(TEXT("CF25R on pad has RCS jets"), Ship->HasRcs());
		TestTrue(TEXT("CF25R on pad has RCS translation authority"),
			Ship->GetRcsAuthority(FVector::UpVector) > 0.01);
		TestTrue(TEXT("CF25R starts parked on the pad"), Ship->IsLandedSleeping());
		State->Phase = 10;
		State->bSawInput = State->bSawFiring = State->bSawChaos = false;
		return true;
	});

	Scenario->AddStep(TEXT("holding K on the clamped pad fires RCS instead of doing nothing"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Ship exists"), Ship) || !GetHomeBody(*this, World, Home)) { return true; }
		if (State->Phase == 10)
		{
			State->bSawInput = false;
			State->bSawFiring = false;
			State->StartSec = Ship->GetStateUniverseTimeSec();
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::K, IE_Pressed, 1.0f));
			State->Phase = 11;
			return false;
		}
		State->bSawInput |= Ship->GetRcsTranslationInput().Equals(FVector::UpVector, 1.0e-3);
		State->bSawFiring |= Ship->IsRcsTranslating();
		if (Ship->GetStateUniverseTimeSec() - State->StartSec < 0.25) { return false; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::K, IE_Released, 0.0f));
		const FCosmRcsSolution& PadOut = Ship->GetLastRcsOutput();
		AddInfo(FString::Printf(TEXT("Pad K: input=%d firing=%d force=%s sleeping=%d dmg=%d parts=%d"),
			State->bSawInput ? 1 : 0, State->bSawFiring ? 1 : 0,
			*PadOut.ForceLocalN.ToString(), Ship->IsLandedSleeping() ? 1 : 0,
			Ship->HasImpactDamage() ? 1 : 0, Ship->GetStats().PartCount));
		TestTrue(TEXT("K key reaches the RCS input on the launch pad"), State->bSawInput);
		TestTrue(TEXT("K key fires RCS jets even while the hull starts launch-clamped"), State->bSawFiring);
		TestTrue(TEXT("Pad RCS firing produces thrust along local +Z"), PadOut.ForceLocalN.Z > 500.0);
		TestFalse(TEXT("Firing RCS on the pad keeps SAS/attitude safe and the hull undamaged"), Ship->HasImpactDamage());
		TestEqual(TEXT("Firing RCS on the pad keeps all 24 parts"), Ship->GetStats().PartCount, 24);

		// Put the craft at 220 km, manual, nose (+Z) tangent so both local +Z
		// (K) and local +X (H) are perpendicular to gravity; gravity then cannot
		// contaminate the measured translation delta-v.
		Ship->SetLandedSleep(false);
		Ship->ClearGroundContact();
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetSasMode(0);
		Ship->SetAutomationCommand({});
		const double R = Home.SurfaceRadiusM + 220000.0;
		const FVector PosRel = FVector(R, 0.0, 0.0);
		const FVector VelRel(0.0, FMath::Sqrt(Home.GM / R), 0.0);
		const FQuat TangentAttitude = FRotationMatrix::MakeFromZX(
			FVector(0.0, 1.0, 0.0), FVector(0.0, 0.0, 1.0)).ToQuat();
		Ship->SetActorRotation(TangentAttitude);
		Ship->SetBodyRelativeState(Home.Handle, PosRel, VelRel);
		State->Phase = 0;
		State->bSawInput = State->bSawFiring = false;
		return true;
	});

	Scenario->AddStep(TEXT("holding K translates the full CF25R stack along local +Z"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		if (!TestNotNull(TEXT("Ship exists"), Ship)) { return true; }
		if (State->Phase == 0)
		{
			// Measure the wet centre-of-mass velocity: the reference origin sits at
			// the old stack base after staging and swings when the hull pitches, so
			// its velocity is not the RCS translation velocity.
			auto ComVel = [Ship]() -> FVector
			{
				return Ship->GetManualLinearVelocityMps()
					+ Ship->GetPhysicsAttitude().RotateVector(FVector::CrossProduct(
						Ship->GetAngularVelocityLocalRad(), Ship->GetCenterOfMassLocalM()));
			};
			State->StartVel = ComVel();
			State->StartAttitude = Ship->GetPhysicsAttitude();
			State->AxisWorld = State->StartAttitude.RotateVector(FVector::UpVector);
			State->StartSec = Ship->GetStateUniverseTimeSec();
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::K, IE_Pressed, 1.0f));
			State->Phase = 1;
			State->bSawInput = false;
			State->bSawFiring = false;
			return false;
		}
		State->bSawInput |= Ship->GetRcsTranslationInput().Equals(FVector::UpVector, 1.0e-3);
		State->bSawFiring |= Ship->IsRcsTranslating();
		if (Ship->GetStateUniverseTimeSec() - State->StartSec < 0.6) { return false; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::K, IE_Released, 0.0f));
		FVector EndVel = Ship->GetManualLinearVelocityMps()
			+ Ship->GetPhysicsAttitude().RotateVector(FVector::CrossProduct(
				Ship->GetAngularVelocityLocalRad(), Ship->GetCenterOfMassLocalM()));
		const FVector LocalDelta = State->StartAttitude.UnrotateVector(EndVel - State->StartVel);
		const double DeltaV = FVector::DotProduct(EndVel - State->StartVel, State->AxisWorld);
		const FCosmRcsSolution& Out = Ship->GetLastRcsOutput();
		AddInfo(FString::Printf(TEXT("Full stack K: input=%d firing=%d force=%s dv=%.4f m/s localDelta=(%.3f,%.3f,%.3f) remaining=%.2f"),
			State->bSawInput ? 1 : 0, State->bSawFiring ? 1 : 0,
			*Out.ForceLocalN.ToString(), DeltaV, LocalDelta.X, LocalDelta.Y, LocalDelta.Z,
			Ship->GetRcsRemainingSec()));
		TestTrue(TEXT("K key reaches the RCS input while the full stack is in orbit"), State->bSawInput);
		TestTrue(TEXT("K key fires RCS jets on the full stack"), State->bSawFiring);
		TestTrue(FString::Printf(TEXT("Full-stack K translation changes velocity (%.4f m/s)"), DeltaV),
			DeltaV > 0.02);

		// Stage in orbit and verify the lander's lateral RCS keys as well.
		Controller.CosmStage();
		TestEqual(TEXT("Staging leaves the CF25R lander on stage 1"), Ship->GetCurrentStage(), 1);
		AddInfo(FString::Printf(TEXT("RCS probe lander: %s"), *DescribeCraftGeometry(*Ship)));
		State->StartVel = Ship->GetManualLinearVelocityMps()
			+ Ship->GetPhysicsAttitude().RotateVector(FVector::CrossProduct(
				Ship->GetAngularVelocityLocalRad(), Ship->GetCenterOfMassLocalM()));
		State->StartAttitude = Ship->GetPhysicsAttitude();
		State->AxisWorld = State->StartAttitude.RotateVector(FVector::ForwardVector);
		State->StartSec = Ship->GetStateUniverseTimeSec();
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::H, IE_Pressed, 1.0f));
		State->Phase = 2;
		State->bSawInput = false;
		State->bSawFiring = false;
		return true;
	});

	Scenario->AddStep(TEXT("holding H translates the staged CF25R lander along local +X"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		if (!TestNotNull(TEXT("Ship exists"), Ship)) { return true; }
		State->bSawInput |= Ship->GetRcsTranslationInput().Equals(FVector::ForwardVector, 1.0e-3);
		State->bSawFiring |= Ship->IsRcsTranslating();
		if (Ship->GetStateUniverseTimeSec() - State->StartSec < 0.6) { return false; }
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::H, IE_Released, 0.0f));
		const FVector EndVel = Ship->GetManualLinearVelocityMps()
			+ Ship->GetPhysicsAttitude().RotateVector(FVector::CrossProduct(
				Ship->GetAngularVelocityLocalRad(), Ship->GetCenterOfMassLocalM()));
		const FVector LocalDelta = State->StartAttitude.UnrotateVector(EndVel - State->StartVel);
		const double DeltaV = LocalDelta.X;
		const FCosmRcsSolution& Out = Ship->GetLastRcsOutput();
		AddInfo(FString::Printf(TEXT("Lander H: input=%d firing=%d force=%s dvX=%.4f m/s localDelta=(%.3f,%.3f,%.3f)"),
			State->bSawInput ? 1 : 0, State->bSawFiring ? 1 : 0,
			*Out.ForceLocalN.ToString(), DeltaV, LocalDelta.X, LocalDelta.Y, LocalDelta.Z));
		TestTrue(TEXT("H key reaches the RCS input on the staged lander"), State->bSawInput);
		TestTrue(TEXT("H key fires RCS jets on the staged lander"), State->bSawFiring);
		TestTrue(FString::Printf(TEXT("Lander H translation changes velocity (%.4f m/s)"), DeltaV),
			DeltaV > 0.05);
		return true;
	});

	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRigidBodyPadStageTest,
	"CosmFoundry.Flight.RigidBody.PadStageStability",
	GameplayFlags)

bool FCosmRigidBodyPadStageTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		TWeakObjectPtr<AVessel> Ship;
		TWeakObjectPtr<AVessel> Child;
		FCosmBodyHandle Body;
		double PadRadiusM = 0.0;
		double StartSec = 0.0;
		double StartAltM = 0.0;
		double MinAltM = 1.0e9;
		double MaxAltM = -1.0e9;
		double MaxSurfaceSpeedMps = 0.0;
		double MaxAngularSpeed = 0.0;
		double ChildStartRelM = 0.0;
		double ChildMinRelM = 1.0e9;
		double ChildMaxRelM = -1.0e9;
		double ChildMaxSurfaceSpeedMps = 0.0;
		int32 Frames = 0;
		int32 ChaosEntries = 0;
		bool bWasChaos = false;
		bool bChildWasChaos = false;
		int32 ChildChaosEntries = 0;
		double LogNextSec = 0.0;
		bool bMeasured = false;
		bool bThrottleStarted = false;
		bool bLiftedOff = false;
		double LiftStartSec = 0.0;
		double LiftStartAltM = 0.0;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("launch the CF25R Pathfinder and let it settle on the equator pad"),
		[this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		AVessel* Ship = State->Ship.Get();
		if (!Ship)
		{
			if (!LaunchCF25R(*this, Controller, Ship)) { return true; }
			State->Ship = Ship;
			State->Body = Home.Handle;
			Controller.CosmWarp(0);
			State->StartSec = Ship->GetStateUniverseTimeSec();
			State->StartAltM = Ship->GetManualRelPosM().Size();
			State->MinAltM = State->MaxAltM = State->StartAltM;
			State->LogNextSec = State->StartSec;
			AddInfo(FString::Printf(TEXT("Pad stage launch: %s alt=%.2f sleeping=%d chaos=%d"),
				*DescribeCraftGeometry(*Ship), State->StartAltM - Home.SurfaceRadiusM,
				Ship->IsLandedSleeping() ? 1 : 0, Ship->IsChaosSurfaceActive() ? 1 : 0));
			return false;
		}
		// Wait for at least one sleeping tick so the parked hull carries the
		// surface co-rotation velocity, as it does in normal play before staging.
		if (Ship->GetStateUniverseTimeSec() - State->StartSec < 0.3
			|| !Ship->IsLandedSleeping() || Ship->GetSurfaceSpeedMps() > 0.5)
		{
			return false;
		}
		AddInfo(FString::Printf(TEXT("Pad stage pre: %s alt=%.2f surfV=%.2f"),
			*DescribeCraftGeometry(*Ship), State->StartAltM - Home.SurfaceRadiusM,
			Ship->GetSurfaceSpeedMps()));
		return true;
	});

	Scenario->AddStep(TEXT("stage the CF25R Pathfinder while it is parked on the pad"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Launched CF25R exists"), Ship != nullptr) || !GetHomeBody(*this, World, Home))
		{
			return true;
		}
		TSet<AVessel*> Existing;
		for (TActorIterator<AVessel> It(&World); It; ++It) { Existing.Add(*It); }
		Controller.CosmStage();
		for (TActorIterator<AVessel> It(&World); It; ++It)
		{
			if (!Existing.Contains(*It)) { State->Child = *It; break; }
		}
		if (!TestTrue(TEXT("Staging on the pad creates the detached booster"), State->Child.IsValid()))
		{
			return true;
		}
		State->StartSec = Ship->GetStateUniverseTimeSec();
		State->StartAltM = Ship->GetManualRelPosM().Size();
		State->MinAltM = State->MaxAltM = State->StartAltM;
		State->LogNextSec = State->StartSec;
		AddInfo(FString::Printf(TEXT("Pad stage post: parent=%s child=%s"),
			*DescribeCraftGeometry(*Ship), *DescribeCraftGeometry(*State->Child.Get())));
		State->ChildStartRelM = State->Child->GetManualRelPosM().Size();
		State->ChildMinRelM = State->ChildMaxRelM = State->ChildStartRelM;
		TestEqual(TEXT("Staging leaves the 13-part lander active"), Ship->GetStats().PartCount, 13);
		TestEqual(TEXT("Staging releases the 11-part booster intact"), State->Child->GetStats().PartCount, 11);
		return true;
	});

	Scenario->AddStep(TEXT("measure both pieces for eight seconds after pad staging"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		AVessel* Child = State->Child.Get();
		if (!TestTrue(TEXT("Parent and child still exist"), Ship && Child)) { return true; }
		++State->Frames;
		UWorld& World = *Controller.GetWorld();
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home) || !Orbit) { return true; }
		const double ParentAlt = Ship->GetManualRelPosM().Size();
		const double SurfaceSpeed = Ship->GetSurfaceSpeedMps();
		const double Omega = Ship->GetAngularVelocityLocalRad().Size();
		State->MinAltM = FMath::Min(State->MinAltM, ParentAlt);
		State->MaxAltM = FMath::Max(State->MaxAltM, ParentAlt);
		State->MaxSurfaceSpeedMps = FMath::Max(State->MaxSurfaceSpeedMps, SurfaceSpeed);
		State->MaxAngularSpeed = FMath::Max(State->MaxAngularSpeed, Omega);
		if (Ship->IsChaosSurfaceActive() && !State->bWasChaos) { ++State->ChaosEntries; }
		State->bWasChaos = Ship->IsChaosSurfaceActive();
		if (Child->IsChaosSurfaceActive() && !State->bChildWasChaos) { ++State->ChildChaosEntries; }
		State->bChildWasChaos = Child->IsChaosSurfaceActive();
		const double ChildRel = Child->GetManualRelPosM().Size();
		State->ChildMinRelM = FMath::Min(State->ChildMinRelM, ChildRel);
		State->ChildMaxRelM = FMath::Max(State->ChildMaxRelM, ChildRel);
		State->ChildMaxSurfaceSpeedMps = FMath::Max(State->ChildMaxSurfaceSpeedMps, Child->GetSurfaceSpeedMps());
		const double Now = Ship->GetStateUniverseTimeSec();
		const double Elapsed = Now - State->StartSec;
		if (Now >= State->LogNextSec)
		{
			State->LogNextSec = Now + 0.5;
			AddInfo(FString::Printf(
				TEXT("PadStage t=%.2f parentAlt=%.2f surfV=%.2f omega=%.2f rails=%d chaos=%d hit=%d dmg=%d parts=%d | childAlt=%.2f surfV=%.2f chaos=%d hit=%d dmg=%d parts=%d"),
				Elapsed, ParentAlt - State->StartAltM, SurfaceSpeed, Omega,
				Ship->IsOnRails() ? 1 : 0, Ship->IsChaosSurfaceActive() ? 1 : 0,
				Ship->GetChaosSurfaceHitCount(), Ship->HasImpactDamage() ? 1 : 0,
				Ship->GetStructureGraph().NumParts(),
				ChildRel - State->ChildStartRelM, Child->GetSurfaceSpeedMps(),
				Child->IsChaosSurfaceActive() ? 1 : 0, Child->GetChaosSurfaceHitCount(),
				Child->HasImpactDamage() ? 1 : 0, Child->GetStats().PartCount));
		}
		if (Elapsed < 8.0) { return false; }
		if (!State->bMeasured)
		{
			State->bMeasured = true;
			AddInfo(FString::Printf(
				TEXT("PadStage summary: frames=%d parentAlt=[%.2f..%.2f] maxSurfV=%.2f maxOmega=%.2f chaosEntries=%d dmg=%d parts=%d sleeping=%d | childRel=[%.2f..%.2f] chaosEntries=%d maxSurfV=%.2f dmg=%d parts=%d sleeping=%d"),
				State->Frames, State->MinAltM - State->StartAltM, State->MaxAltM - State->StartAltM,
				State->MaxSurfaceSpeedMps, State->MaxAngularSpeed, State->ChaosEntries,
				Ship->HasImpactDamage() ? 1 : 0, Ship->GetStats().PartCount,
				Ship->IsLandedSleeping() ? 1 : 0,
				State->ChildMinRelM - State->ChildStartRelM, State->ChildMaxRelM - State->ChildStartRelM,
				State->ChildChaosEntries, State->ChildMaxSurfaceSpeedMps,
				Child->HasImpactDamage() ? 1 : 0, Child->GetStats().PartCount,
				Child->IsLandedSleeping() ? 1 : 0));
			TestFalse(TEXT("Pad staging does not fracture the upper stage"), Ship->HasImpactDamage());
			TestFalse(TEXT("Pad staging does not fracture the detached booster"), Child->HasImpactDamage());
			TestEqual(TEXT("Upper stage keeps all 13 lander parts"), Ship->GetStats().PartCount, 13);
			TestEqual(TEXT("Detached booster keeps all 11 parts"), Child->GetStats().PartCount, 11);
			TestTrue(TEXT("Upper stage stays near the pad (no contact explosion)"),
				State->MaxAltM - State->StartAltM < 5.0);
			TestTrue(TEXT("Detached booster stays near the pad"),
				State->ChildMaxRelM - State->ChildStartRelM < 5.0);
			TestTrue(FString::Printf(TEXT("Upper stage settles (surfV %.2f m/s)"), Ship->GetSurfaceSpeedMps()),
				Ship->GetSurfaceSpeedMps() < 0.5);
		}
		return true;
	}, 60.0);

	Scenario->AddStep(TEXT("throttling up after pad staging lifts the lander cleanly and leaves the booster asleep"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		AVessel* Child = State->Child.Get();
		if (!TestTrue(TEXT("Parent and child still exist"), Ship && Child)) { return true; }
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		if (!State->bLiftedOff)
		{
			if (!State->bThrottleStarted)
			{
				State->bThrottleStarted = true;
				State->LiftStartSec = Ship->GetStateUniverseTimeSec();
				State->LiftStartAltM = Ship->GetManualRelPosM().Size();
				// Simulated physical W key: the controller converts it into the
				// virtual throttle axis, exactly like holding the key in play.
				Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Pressed, 1.0f));
				return false;
			}
			const double Elapsed = Ship->GetStateUniverseTimeSec() - State->LiftStartSec;
			const double RiseM = Ship->GetManualRelPosM().Size() - State->LiftStartAltM;
			if (RiseM < 25.0 && Elapsed < 8.0) { return false; }
			Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::W, IE_Released, 0.0f));
			Ship->SetVirtualThrottleAxis(0.0f);
			Ship->CutThrottle();
			State->bLiftedOff = true;
			AddInfo(FString::Printf(TEXT("PadStage lift-off: rise=%.2f m elapsed=%.2f s dmg=%d parts=%d chaos=%d surfV=%.2f | child dmg=%d parts=%d altVar=%.2f sleeping=%d"),
				RiseM, Elapsed, Ship->HasImpactDamage() ? 1 : 0, Ship->GetStats().PartCount,
				Ship->IsChaosSurfaceActive() ? 1 : 0, Ship->GetSurfaceSpeedMps(),
				Child->HasImpactDamage() ? 1 : 0, Child->GetStats().PartCount,
				Child->GetManualRelPosM().Size() - State->ChildStartRelM,
				Child->IsLandedSleeping() ? 1 : 0));
			TestTrue(FString::Printf(TEXT("Held throttle lifts the lander off the pad (rise %.2f m)"), RiseM),
				RiseM > 20.0);
			TestFalse(TEXT("Lift-off after pad staging does not damage the lander"), Ship->HasImpactDamage());
			TestEqual(TEXT("Lander keeps all 13 parts after lift-off"), Ship->GetStats().PartCount, 13);
			TestEqual(TEXT("Staging stage stays at stage 1 after lift-off"), Ship->GetCurrentStage(), 1);
			TestFalse(TEXT("Lift-off does not damage the parked booster"), Child->HasImpactDamage());
			TestEqual(TEXT("Booster keeps all 11 parts on the pad"), Child->GetStats().PartCount, 11);
			TestTrue(TEXT("Booster remains asleep on the pad while the lander climbs"),
				FMath::Abs(Child->GetManualRelPosM().Size() - State->ChildStartRelM) < 0.5);
		}
		return true;
	}, 30.0);

	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRigidBodyRotatingLandingTest,
	"CosmFoundry.Flight.RigidBody.RotatingLandingSettle",
	GameplayFlags)

bool FCosmRigidBodyRotatingLandingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		FCosmBodyHandle Body;
		FVector Dir = FVector::ForwardVector;
		FVector Tangent = FVector::RightVector;
		FVector Spin = FVector::ZeroVector;
		double GroundRadiusM = 0.0;
		double DropHeightM = 30.0;
		double StartSec = 0.0;
		double FirstContactSec = -1.0;
		double FirstContactAltM = 0.0;
		double MaxAltAfterContactM = -1.0e9;
		double MinAltAfterContactM = 1.0e9;
		double MaxUpSpeedAfterContactMps = 0.0;
		double MaxSurfaceRelSpeedMps = 0.0;
		double LastAltitudeM = 0.0;
		double MaxLateStepM = 0.0;
		int32 ContactEvents = 0;
		int32 VerticalDirectionChanges = 0;
		int32 Frames = 0;
		int32 ChaosEntries = 0;
		int32 Phase = 0;
		double LastRadialVel = 0.0;
		double LogNextSec = 0.0;
		bool bWasChaos = false;
		double ReleaseSec = 0.0;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("drop a four-leg pod 4 m above rotating equatorial terrain"),
		[this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Ship and home body"), Ship && GetHomeBody(*this, World, Home))) { return true; }
		if (!TestTrue(TEXT("Four-leg pod"), InstallFourLegPod(*this, *Ship))) { return true; }
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
		if (!TestTrue(TEXT("Orbit, time and planet"), Orbit && Time && Planet)) { return true; }
		Controller.CosmWarp(0);
		// Find a flat, dry equatorial site well away from the demo base.
		FVector Dir = FVector::ForwardVector;
		FCosmSurfaceSample Surface;
		double BestSlope = 1.0e9;
		const double EpochSec = Ship->GetStateUniverseTimeSec();
		for (int32 Index = 0; Index < 36; ++Index)
		{
			const double Angle = UE_DOUBLE_TWO_PI * static_cast<double>(Index) / 36.0;
			const FVector Candidate(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
			FCosmSurfaceSample Sample;
			if (!CosmFlightSurface::SampleContact(*Planet, Home.Handle, EpochSec,
				Candidate * Home.SurfaceRadiusM, Sample))
			{
				continue;
			}
			const double Height = Sample.GetSurfaceHeightM();
			if (Height < Sample.SeaLevelM + 150.0 || Sample.DeckHeightM.IsSet())
			{
				continue;
			}
			const FVector Tangent = FVector::CrossProduct(FVector::UpVector, Candidate).GetSafeNormal();
			const double Delta = 12.0 / Home.SurfaceRadiusM;
			FCosmSurfaceSample SideA, SideB;
			if (!CosmFlightSurface::SampleContact(*Planet, Home.Handle, EpochSec,
				(Candidate + Tangent * Delta).GetSafeNormal() * Home.SurfaceRadiusM, SideA)
				|| !CosmFlightSurface::SampleContact(*Planet, Home.Handle, EpochSec,
					(Candidate - Tangent * Delta).GetSafeNormal() * Home.SurfaceRadiusM, SideB))
			{
				continue;
			}
			const double Slope = FMath::Abs(SideA.GetSurfaceHeightM() - Height)
				+ FMath::Abs(SideB.GetSurfaceHeightM() - Height);
			if (Slope < BestSlope)
			{
				BestSlope = Slope;
				Dir = Candidate;
				Surface = Sample;
			}
		}
		if (!TestTrue(TEXT("Found a flat dry equatorial landing site"), BestSlope < 1.0e8))
		{
			return true;
		}
		State->Body = Home.Handle;
		State->Dir = Dir;
		State->Tangent = FVector::CrossProduct(FVector::UpVector, Dir).GetSafeNormal();
		State->Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle);
		State->GroundRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
		State->DropHeightM = 4.0;
		const FVector PosRel = Dir * (State->GroundRadiusM + Ship->GetGroundContactReachM() + State->DropHeightM);
		// Co-rotate with the ground, then add a clear 4 m/s surface-relative
		// horizontal velocity for friction to remove.
		const FVector SurfaceVel = FVector::CrossProduct(State->Spin, PosRel);
		const FVector RelVel = SurfaceVel + State->Tangent * 4.0;
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetSasMode(0);
		Ship->SetAutomationCommand({});
		if (!TestTrue(TEXT("Make the pod manual"), !Ship->IsOnRails() || (Ship->ToggleManual(), !Ship->IsOnRails())))
		{
			return true;
		}
		Ship->ClearGroundContact();
		Ship->SetLandedSleep(false);
		Ship->SetBodyRelativeState(Home.Handle, PosRel, RelVel);
		Ship->AlignToLaunchPad(Dir, State->Tangent);
		// Refresh the ground contact immediately so the drop does not depend on
		// the player controller's next PQS sample.
		Ship->SetGroundContact(Home.Handle, State->GroundRadiusM, Ship->GetGroundContactClearanceM());
		State->StartSec = Ship->GetStateUniverseTimeSec();
		State->ReleaseSec = State->StartSec;
		State->LastAltitudeM = State->DropHeightM;
		State->LastRadialVel = FVector::DotProduct(RelVel, Dir);
		State->LogNextSec = State->StartSec;
		Ship->OnTerrainContact.AddLambda([State](AVessel& Vessel, FCosmBodyHandle, const FVector&, const FVector& Incoming)
		{
			++State->ContactEvents;
			if (State->FirstContactSec < 0.0)
			{
				State->FirstContactSec = Vessel.GetStateUniverseTimeSec();
			}
		});
		AddInfo(FString::Printf(TEXT("Drop setup: dir=%s groundR=%.2f terrainH=%.1f slope=%.2f posAlt=%.2f reach=%.2f spin=%.4f surfV=%.2f drop=%.1f"),
			*Dir.ToString(), State->GroundRadiusM, Surface.GetSurfaceHeightM(), BestSlope, PosRel.Size(),
			Ship->GetGroundContactReachM(), State->Spin.Size(), SurfaceVel.Size(), State->DropHeightM));
		return true;
	});

	Scenario->AddStep(TEXT("measure bounce, friction and settle over twelve seconds"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Ship exists"), Ship != nullptr) || !GetHomeBody(*this, World, Home)) { return true; }
		++State->Frames;
		const double Now = Ship->GetStateUniverseTimeSec();
		const double Elapsed = Now - State->StartSec;
		const FVector PosRel = Ship->GetManualRelPosM();
		const FVector VelRel = Ship->GetManualLinearVelocityMps();
		const double AltM = PosRel.Size() - State->GroundRadiusM - Ship->GetGroundContactReachM();
		const double RadialVel = FVector::DotProduct(VelRel, PosRel.GetSafeNormal());
		const FVector SurfaceVel = FVector::CrossProduct(State->Spin, PosRel);
		const FVector SurfRelVel = VelRel - SurfaceVel;
		const double SurfaceRelSpeed = FVector::DotProduct(SurfRelVel, State->Dir);
		const double SurfaceRelHorizontal = (SurfRelVel - State->Dir * FVector::DotProduct(SurfRelVel, State->Dir)).Size();
		if (Ship->IsChaosSurfaceActive() && !State->bWasChaos) { ++State->ChaosEntries; }
		State->bWasChaos = Ship->IsChaosSurfaceActive();
		if (State->ContactEvents > 0)
		{
			if (State->FirstContactSec < 0.0) { State->FirstContactSec = Now; State->FirstContactAltM = AltM; }
			State->MaxAltAfterContactM = FMath::Max(State->MaxAltAfterContactM, AltM);
			State->MinAltAfterContactM = FMath::Min(State->MinAltAfterContactM, AltM);
			State->MaxUpSpeedAfterContactMps = FMath::Max(State->MaxUpSpeedAfterContactMps, RadialVel);
			State->MaxSurfaceRelSpeedMps = FMath::Max(State->MaxSurfaceRelSpeedMps, SurfaceRelHorizontal);
			if (FMath::Abs(RadialVel) > 0.05 && FMath::Abs(State->LastRadialVel) > 0.05
				&& FMath::Sign(RadialVel) != FMath::Sign(State->LastRadialVel))
			{
				++State->VerticalDirectionChanges;
			}
			if (Now - State->FirstContactSec > 4.0)
			{
				State->MaxLateStepM = FMath::Max(State->MaxLateStepM, FMath::Abs(AltM - State->LastAltitudeM));
			}
			State->LastRadialVel = RadialVel;
		}
		State->LastAltitudeM = AltM;
		if (Now >= State->LogNextSec)
		{
			State->LogNextSec = Now + 0.25;
			AddInfo(FString::Printf(
				TEXT("Drop t=%.2f alt=%.3f radV=%.3f surfRelH=%.3f localH=%.3f speed(surface)=%.3f omega=%.2f chaos=%d hits=%d contacts=%d dmg=%d sleep=%d"),
				Elapsed, AltM, RadialVel, SurfaceRelHorizontal, SurfaceRelSpeed,
				Ship->GetSurfaceSpeedMps(), Ship->GetAngularVelocityLocalRad().Size(),
				Ship->IsChaosSurfaceActive() ? 1 : 0, Ship->GetChaosSurfaceHitCount(),
				State->ContactEvents, Ship->HasImpactDamage() ? 1 : 0, Ship->IsLandedSleeping() ? 1 : 0));
		}
		if (Elapsed < 12.0) { return false; }
		AddInfo(FString::Printf(
			TEXT("Drop summary: frames=%d chaosEntries=%d contacts=%d dirChanges=%d maxAltAfterContact=%.3f minAlt=%.3f maxUp=%.3f maxSurfH=%.3f lateStep=%.4f finalAlt=%.3f finalSurfH=%.3f finalOmega=%.3f dmg=%d"),
			State->Frames, State->ChaosEntries, State->ContactEvents, State->VerticalDirectionChanges,
			State->MaxAltAfterContactM, State->MinAltAfterContactM, State->MaxUpSpeedAfterContactMps,
			State->MaxSurfaceRelSpeedMps, State->MaxLateStepM, AltM, SurfaceRelHorizontal,
			Ship->GetAngularVelocityLocalRad().Size(), Ship->HasImpactDamage() ? 1 : 0));
		TestFalse(TEXT("Soft rotating-equator drop does not damage the pod"), Ship->HasImpactDamage());
		TestTrue(FString::Printf(TEXT("Pod does not bounce high after contact (maxUp %.2f m/s, dirChanges %d)"),
			State->MaxUpSpeedAfterContactMps, State->VerticalDirectionChanges),
			State->MaxUpSpeedAfterContactMps < 1.0 && State->VerticalDirectionChanges <= 3);
		TestTrue(FString::Printf(TEXT("Surface-relative horizontal speed is damped (%.3f m/s)"), SurfaceRelHorizontal),
			SurfaceRelHorizontal < 0.5);
		TestTrue(FString::Printf(TEXT("Pod stays on the ground in the late window (step %.4f m)"), State->MaxLateStepM),
			State->MaxLateStepM < 0.02);
		TestTrue(FString::Printf(TEXT("Reported surface speed matches rest (%.3f m/s)"), Ship->GetSurfaceSpeedMps()),
			Ship->GetSurfaceSpeedMps() < 0.5);
		TestTrue(FString::Printf(TEXT("Pod spin is damped to rest (%.3f rad/s)"),
			Ship->GetAngularVelocityLocalRad().Size()), Ship->GetAngularVelocityLocalRad().Size() < 0.08);
		return true;
	}, 90.0);

	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmRigidBodyCF25RLanderLandingTest,
	"CosmFoundry.Flight.RigidBody.CF25RLanderLanding",
	GameplayFlags)

bool FCosmRigidBodyCF25RLanderLandingTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	struct FState
	{
		TWeakObjectPtr<AVessel> Ship;
		FCosmBodyHandle Body;
		FVector Dir = FVector::ForwardVector;
		FVector Tangent = FVector::RightVector;
		FVector Spin = FVector::ZeroVector;
		double GroundRadiusM = 0.0;
		double StartSec = 0.0;
		double FirstContactSec = -1.0;
		double MaxAltAfterContactM = -1.0e9;
		double MinAltAfterContactM = 1.0e9;
		double MaxUpSpeedAfterContactMps = 0.0;
		double MaxLateStepM = 0.0;
		double LastAltitudeM = 0.0;
		double LastRadialVel = 0.0;
		double LogNextSec = 0.0;
		int32 ContactEvents = 0;
		int32 VerticalDirectionChanges = 0;
		int32 Frames = 0;
		int32 ChaosEntries = 0;
		bool bWasChaos = false;
		bool bPlaced = false;
	};
	const TSharedRef<FState> State = MakeShared<FState>();
	auto* Scenario = new FGameplayScenario(*this);

	Scenario->AddStep(TEXT("launch the CF25R Pathfinder and wait for the parked stack to carry co-rotation"),
		[this, State](ACosmPlayerController& Controller)
	{
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!GetHomeBody(*this, World, Home)) { return true; }
		AVessel* Ship = State->Ship.Get();
		if (!Ship)
		{
			if (!LaunchCF25R(*this, Controller, Ship)) { return true; }
			State->Ship = Ship;
			State->Body = Home.Handle;
			Controller.CosmWarp(0);
			State->StartSec = Ship->GetStateUniverseTimeSec();
			return false;
		}
		if (Ship->GetStateUniverseTimeSec() - State->StartSec < 0.3
			|| !Ship->IsLandedSleeping() || Ship->GetSurfaceSpeedMps() > 0.5)
		{
			return false;
		}
		return true;
	});

	Scenario->AddStep(TEXT("stage to the lander and drop it upright onto flat rotating equatorial terrain"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		UWorld& World = *Controller.GetWorld();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("Ship exists"), Ship != nullptr) || !GetHomeBody(*this, World, Home)) { return true; }
		if (!State->bPlaced)
		{
			Controller.CosmStage();
			TestEqual(TEXT("Staging leaves the 13-part CF25R lander active"), Ship->GetCurrentStage(), 1);
			TestEqual(TEXT("Lander keeps all 13 parts after staging"), Ship->GetStats().PartCount, 13);
			const ACosmPlanetActor* Planet = UCosmPlanetSceneSubsystem::FindPlanet(&World, Home.Handle);
			UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
			UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
			if (!TestTrue(TEXT("Orbit, time and planet"), Orbit && Time && Planet)) { return true; }
			FVector Dir = FVector::ForwardVector;
			FCosmSurfaceSample Surface;
			double BestSlope = 1.0e9;
			const double EpochSec = Ship->GetStateUniverseTimeSec();
			for (int32 Index = 0; Index < 36; ++Index)
			{
				const double Angle = UE_DOUBLE_TWO_PI * static_cast<double>(Index) / 36.0;
				const FVector Candidate(FMath::Cos(Angle), FMath::Sin(Angle), 0.0);
				FCosmSurfaceSample Sample;
				if (!CosmFlightSurface::SampleContact(*Planet, Home.Handle, EpochSec,
					Candidate * Home.SurfaceRadiusM, Sample))
				{
					continue;
				}
				if (Sample.GetSurfaceHeightM() < Sample.SeaLevelM + 150.0 || Sample.DeckHeightM.IsSet())
				{
					continue;
				}
				const FVector CandidateTangent = FVector::CrossProduct(FVector::UpVector, Candidate).GetSafeNormal();
				const double Delta = 12.0 / Home.SurfaceRadiusM;
				FCosmSurfaceSample SideA, SideB;
				if (!CosmFlightSurface::SampleContact(*Planet, Home.Handle, EpochSec,
					(Candidate + CandidateTangent * Delta).GetSafeNormal() * Home.SurfaceRadiusM, SideA)
					|| !CosmFlightSurface::SampleContact(*Planet, Home.Handle, EpochSec,
						(Candidate - CandidateTangent * Delta).GetSafeNormal() * Home.SurfaceRadiusM, SideB))
				{
					continue;
				}
				const double Slope = FMath::Abs(SideA.GetSurfaceHeightM() - Sample.GetSurfaceHeightM())
					+ FMath::Abs(SideB.GetSurfaceHeightM() - Sample.GetSurfaceHeightM());
				if (Slope < BestSlope)
				{
					BestSlope = Slope;
					Dir = Candidate;
					Surface = Sample;
				}
			}
			if (!TestTrue(TEXT("Found a flat dry equatorial site for the lander"), BestSlope < 1.0e8))
			{
				return true;
			}
			State->Dir = Dir;
			State->Tangent = FVector::CrossProduct(FVector::UpVector, Dir).GetSafeNormal();
			State->Spin = UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle);
			State->GroundRadiusM = Surface.DatumRadiusM + Surface.GetSurfaceHeightM();
			const double ReachM = Ship->GetGroundContactReachM();
			const double DropHeightM = 4.0;
			const FVector PosRel = Dir * (State->GroundRadiusM + ReachM + DropHeightM);
			const FVector RelVel = FVector::CrossProduct(State->Spin, PosRel);
			Ship->SetLandedSleep(false);
			Ship->ClearGroundContact();
			Ship->CutThrottle();
			Ship->StopRcs();
			Ship->SetSasMode(0);
			Ship->SetAutomationCommand({});
			Ship->SetBodyRelativeState(Home.Handle, PosRel, RelVel);
			Ship->AlignToLaunchPad(Dir, State->Tangent);
			Ship->SetGroundContact(Home.Handle, State->GroundRadiusM, Ship->GetGroundContactClearanceM());
			State->StartSec = Ship->GetStateUniverseTimeSec();
			State->LastAltitudeM = DropHeightM;
			State->LogNextSec = State->StartSec;
			State->bPlaced = true;
			Ship->OnTerrainContact.AddLambda([State](AVessel& Vessel, FCosmBodyHandle, const FVector&, const FVector&)
			{
				++State->ContactEvents;
				if (State->FirstContactSec < 0.0)
				{
					State->FirstContactSec = Vessel.GetStateUniverseTimeSec();
				}
			});
			AddInfo(FString::Printf(TEXT("Lander drop setup: dir=%s groundR=%.2f slope=%.2f %s rootAlt=%.2f physicalBottomAlt=%.2f spinV=%.2f"),
				*Dir.ToString(), State->GroundRadiusM, BestSlope, *DescribeCraftGeometry(*Ship),
				PosRel.Size() - State->GroundRadiusM,
				PosRel.Size() + (0.5 - Ship->GetGroundContactClearanceM()) - State->GroundRadiusM,
				FVector::CrossProduct(State->Spin, PosRel).Size()));
			return false;
		}
		return true;
	});

	Scenario->AddStep(TEXT("measure the CF25R lander landing, friction and rest over ten seconds"),
		[this, State](ACosmPlayerController& Controller)
	{
		AVessel* Ship = State->Ship.Get();
		if (!TestTrue(TEXT("Lander exists"), Ship != nullptr)) { return true; }
		++State->Frames;
		const double Now = Ship->GetStateUniverseTimeSec();
		const double Elapsed = Now - State->StartSec;
		const FVector PosRel = Ship->GetManualRelPosM();
		const FQuat Att = Ship->GetPhysicsAttitude();
		const FVector ComLocal = Ship->GetCenterOfMassLocalM();
		const FVector ComVel = Ship->GetManualLinearVelocityMps()
			+ Att.RotateVector(FVector::CrossProduct(Ship->GetAngularVelocityLocalRad(), ComLocal));
		const FVector UpDir = PosRel.GetSafeNormal();
		const double AltM = PosRel.Size() - State->GroundRadiusM - Ship->GetGroundContactReachM();
		const double RadialVel = FVector::DotProduct(ComVel, UpDir);
		const FVector ComRelM = PosRel + Att.RotateVector(ComLocal);
		const FVector SurfRel = ComVel - FVector::CrossProduct(State->Spin, ComRelM);
		const double SurfRelSpeed = SurfRel.Size();
		if (Ship->IsChaosSurfaceActive() && !State->bWasChaos) { ++State->ChaosEntries; }
		State->bWasChaos = Ship->IsChaosSurfaceActive();
		if (State->ContactEvents > 0)
		{
			State->MaxAltAfterContactM = FMath::Max(State->MaxAltAfterContactM, AltM);
			State->MinAltAfterContactM = FMath::Min(State->MinAltAfterContactM, AltM);
			State->MaxUpSpeedAfterContactMps = FMath::Max(State->MaxUpSpeedAfterContactMps, RadialVel);
			if (FMath::Abs(RadialVel) > 0.05 && FMath::Abs(State->LastRadialVel) > 0.05
				&& FMath::Sign(RadialVel) != FMath::Sign(State->LastRadialVel))
			{
				++State->VerticalDirectionChanges;
			}
			if (State->FirstContactSec >= 0.0 && Now - State->FirstContactSec > 4.0)
			{
				State->MaxLateStepM = FMath::Max(State->MaxLateStepM, FMath::Abs(AltM - State->LastAltitudeM));
			}
			State->LastRadialVel = RadialVel;
		}
		State->LastAltitudeM = AltM;
		if (Now >= State->LogNextSec)
		{
			State->LogNextSec = Now + 0.25;
			AddInfo(FString::Printf(
				TEXT("LanderDrop t=%.2f alt=%.3f radV=%.3f surfRel=%.3f omega=%.3f chaos=%d hits=%d contacts=%d dmg=%d parts=%d"),
				Elapsed, AltM, RadialVel, SurfRelSpeed, Ship->GetAngularVelocityLocalRad().Size(),
				Ship->IsChaosSurfaceActive() ? 1 : 0, Ship->GetChaosSurfaceHitCount(),
				State->ContactEvents, Ship->HasImpactDamage() ? 1 : 0, Ship->GetStats().PartCount));
		}
		if (Elapsed < 10.0) { return false; }
		AddInfo(FString::Printf(
			TEXT("LanderDrop summary: frames=%d chaosEntries=%d contacts=%d dirChanges=%d maxAlt=%.3f minAlt=%.3f maxUp=%.3f lateStep=%.4f finalAlt=%.3f surfRel=%.3f omega=%.3f dmg=%d parts=%d"),
			State->Frames, State->ChaosEntries, State->ContactEvents, State->VerticalDirectionChanges,
			State->MaxAltAfterContactM, State->MinAltAfterContactM, State->MaxUpSpeedAfterContactMps,
			State->MaxLateStepM, AltM, SurfRelSpeed, Ship->GetAngularVelocityLocalRad().Size(),
			Ship->HasImpactDamage() ? 1 : 0, Ship->GetStats().PartCount));
		TestFalse(TEXT("Soft rotating-equator lander drop does not damage the lander"), Ship->HasImpactDamage());
		TestEqual(TEXT("Lander keeps all 13 parts after touchdown"), Ship->GetStats().PartCount, 13);
		TestTrue(FString::Printf(TEXT("Lander does not bounce after contact (maxUp %.2f m/s, dirChanges %d)"),
			State->MaxUpSpeedAfterContactMps, State->VerticalDirectionChanges),
			State->MaxUpSpeedAfterContactMps < 1.0 && State->VerticalDirectionChanges <= 3);
		TestTrue(FString::Printf(TEXT("Lander surface-relative speed settles (%.3f m/s)"), SurfRelSpeed),
			SurfRelSpeed < 0.3);
		TestTrue(FString::Printf(TEXT("Lander stops rotating (%.3f rad/s)"), Ship->GetAngularVelocityLocalRad().Size()),
			Ship->GetAngularVelocityLocalRad().Size() < 0.08);
		TestTrue(FString::Printf(TEXT("Lander stays on the ground in the late window (step %.4f m)"), State->MaxLateStepM),
			State->MaxLateStepM < 0.02);
		return true;
	}, 90.0);

	AddCommand(Scenario);
	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS
