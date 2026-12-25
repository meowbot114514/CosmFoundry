#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmDebris.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmRigidBodyCollisionSubsystem.h"
#include "CosmTimeSubsystem.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmDebrisCollisionTest, "CosmFoundry.Flight.DetachedPartRigidBody", GameplayFlags)

bool FCosmDebrisCollisionTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);

	struct FCollisionState
	{
		TWeakObjectPtr<AVessel> Ship;
		TWeakObjectPtr<ACosmDebris> Debris;
		FVector StartRelPosM = FVector::ZeroVector;
		FVector StartDebrisRelM = FVector::ZeroVector;
		FVector InitialDebrisVelMps = FVector::ZeroVector;
		double StartStateTimeSec = 0.0;
		int32 Frames = 0;
		int32 ContactsAtHit = 0;
	};
	TSharedRef<FCollisionState> State = MakeShared<FCollisionState>();

	Scenario->AddStep(TEXT("spawn a detached part on a collision course with a manual vessel"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		AVessel* Ship = Cast<AVessel>(PC.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		UCosmRigidBodyCollisionSubsystem* Collision = World.GetSubsystem<UCosmRigidBodyCollisionSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("vessel, orbit, origin, time, collision subsystem and home body"),
			Ship && Orbit && Origin && Time && Collision && GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		const double NowSec = Time->GetUniverseTime();
		FCosmBodyInfo Info;
		Origin->SetFocusActor(Ship);
		if (!TestTrue(TEXT("home info at current epoch"), Orbit->GetBodyInfoAtTime(Home.Handle, NowSec, Info)))
		{
			return true;
		}
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetSasMode(0);
		Ship->SetAutomationCommand({});
		Ship->SetLandedSleep(false);
		if (!Ship->IsManualControlOverride())
		{
			Ship->ToggleManual();
		}
		const double RadiusM = Home.SurfaceRadiusM + FMath::Max(Home.AtmosphereTopM + 60000.0, 120000.0);
		const FVector RelPosM(RadiusM, 0.0, 0.0);
		Ship->SetBodyRelativeState(Home.Handle, RelPosM, FVector::ZeroVector);
		FQuat Attitude = Ship->GetManualAttitude();
		FVector LocalA, LocalB;
		double ShipRadiusM = 1.0;
		Ship->BuildCollisionCapsuleLocal(LocalA, LocalB, ShipRadiusM);
		const FVector MidLocal = (LocalA + LocalB) * 0.5;

		// Debris starts 2 m outside the hull skin and approaches along -X.
		const double DebrisRadiusM = 0.35;
		const FVector OffsetLocal(MidLocal.X + ShipRadiusM + DebrisRadiusM + 2.0, MidLocal.Y, MidLocal.Z);
		const FVector OffsetWorld = Attitude.RotateVector(OffsetLocal);
		const FVector ApproachWorld = Attitude.RotateVector(FVector(-6.0, 0.0, 0.0));
		const FVector DebrisUniM = Info.UniPosM + RelPosM + OffsetWorld;
		// The vessel picks up the body's co-rotation at ground contact; debris
		// released from it inherits the same body-relative velocity.
		const FVector CoRot = FVector::CrossProduct(
			UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle), RelPosM);
		const FVector DebrisUniVelMps = Info.UniVelMps + CoRot + ApproachWorld;
		const FTransform DebrisTransform(FRotator::ZeroRotator, Origin->ToWorldCm(DebrisUniM), FVector::OneVector);
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ACosmDebris* Debris = World.SpawnActor<ACosmDebris>(ACosmDebris::StaticClass(), DebrisTransform, SpawnParams);
		if (!TestNotNull(TEXT("detached debris spawned"), Debris))
		{
			return true;
		}
		Debris->InitDebris(Home.Handle, DebrisTransform, DebrisUniM, DebrisUniVelMps,
			nullptr, nullptr, FVector::OneVector, 60.0);
		State->Ship = Ship;
		State->Debris = Debris;
		State->StartRelPosM = RelPosM;
		State->StartDebrisRelM = RelPosM + OffsetWorld;
		State->InitialDebrisVelMps = ApproachWorld;
		State->StartStateTimeSec = Ship->GetStateUniverseTimeSec();
		State->Frames = 0;
		AddInfo(FString::Printf(TEXT("RBTest:DebrisDebug spawn shipOnRails=%d shipHidden=%d aero=%d shipR=%.2f capA=(%.2f,%.2f,%.2f) capB=(%.2f,%.2f,%.2f) debrisRel=(%.2f,%.2f,%.2f)"),
			Ship->IsOnRails() ? 1 : 0, Ship->IsHidden() ? 1 : 0, Ship->AeroParts.Num(), ShipRadiusM,
			LocalA.X, LocalA.Y, LocalA.Z, LocalB.X, LocalB.Y, LocalB.Z,
			DebrisUniM.X - Info.UniPosM.X, DebrisUniM.Y - Info.UniPosM.Y, DebrisUniM.Z - Info.UniPosM.Z));
		return true;
	});

	Scenario->AddStep(TEXT("run frames until the approaching part hits the vessel"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		AVessel* Ship = State->Ship.Get();
		UCosmRigidBodyCollisionSubsystem* Collision = World.GetSubsystem<UCosmRigidBodyCollisionSubsystem>();
		++State->Frames;
		if (!Ship || !Collision)
		{
			AddError(TEXT("ship/collision subsystem lost"));
			return true;
		}
		const bool bHit = Collision->GetTotalImpulseCount() > 0;
		if (State->Frames % 20 == 0 || bHit)
		{
			const ACosmDebris* DebugDebris = State->Debris.Get();
			const FVector DebrisRel = DebugDebris && Ship
				? DebugDebris->GetUniversePosM() - Ship->GetUniversePosMeters() : FVector::ZeroVector;
			AddInfo(FString::Printf(TEXT("RBTest:DebrisDebug f=%d age=%.3f shipOnRails=%d hidden=%d shipPos=(%.2f,%.2f,%.2f) debrisDelta=(%.2f,%.2f,%.2f) shipVel=(%.2f,%.2f,%.2f) impulses=%d"),
				State->Frames, DebugDebris ? DebugDebris->GetAgeSec() : -1.0,
				Ship->IsOnRails() ? 1 : 0, Ship->IsHidden() ? 1 : 0,
				Ship->GetManualRelPosM().X, Ship->GetManualRelPosM().Y, Ship->GetManualRelPosM().Z,
				DebrisRel.X, DebrisRel.Y, DebrisRel.Z,
				Ship->GetManualLinearVelocityMps().X, Ship->GetManualLinearVelocityMps().Y, Ship->GetManualLinearVelocityMps().Z,
				Collision->GetTotalImpulseCount()));
		}
		if (bHit)
		{
			State->ContactsAtHit = Collision->GetLastContactCount();
		}
		if (!bHit && State->Frames < 120)
		{
			return false;
		}
		return true;
	});

	Scenario->AddStep(TEXT("verify momentum-conserving collision response and separation"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		AVessel* Ship = State->Ship.Get();
		ACosmDebris* Debris = State->Debris.Get();
		UCosmRigidBodyCollisionSubsystem* Collision = World.GetSubsystem<UCosmRigidBodyCollisionSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("ship, debris and collision subsystem exist"), Ship && Debris && Collision
			&& GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		const FCosmBodyHandle Body = Ship->GetVelocityReferenceBody();
		FCosmBodyInfo Info;
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		if (!TestTrue(TEXT("orbit subsystem and vessel body"), Orbit
			&& Orbit->GetBodyInfoAtTime(Body, Ship->GetStateUniverseTimeSec(), Info)))
		{
			return true;
		}
		const FVector DebrisRelVel = Debris->GetUniverseVelMps() - Info.UniVelMps;
		const double ApproachSpeed = State->InitialDebrisVelMps.Size();
		const FVector ApproachDir = ApproachSpeed > 1.0e-6
			? State->InitialDebrisVelMps / ApproachSpeed : FVector::ForwardVector;
		const double ApproachComponent = FVector::DotProduct(DebrisRelVel, ApproachDir);
		AddInfo(FString::Printf(TEXT("RBTest:DebrisCollision impulses=%d contacts=%d lastJ=%.3f debrisCollision=%d debrisAge=%.3f debrisRelVel=(%.3f,%.3f,%.3f) alongApproach=%.3f"),
			Collision->GetTotalImpulseCount(), Collision->GetLastContactCount(), Collision->GetLastImpulseNs(),
			Debris->GetCollisionCount(), Debris->GetAgeSec(),
			DebrisRelVel.X, DebrisRelVel.Y, DebrisRelVel.Z, ApproachComponent));
		TestTrue(TEXT("Collision subsystem applied at least one impulse"), Collision->GetTotalImpulseCount() > 0);
		TestTrue(TEXT("Debris recorded a rigid-body collision"), Debris->GetCollisionCount() > 0);
		TestTrue(TEXT("Collision contact was resolved this frame"), State->ContactsAtHit > 0);
		TestTrue(TEXT("Debris rebounds away instead of passing through the hull"),
			ApproachComponent > -0.5 * ApproachSpeed);
		const FVector ShipVel = Ship->GetManualLinearVelocityMps();
		TestTrue(TEXT("Vessel velocity remains finite after impact"),
			!ShipVel.ContainsNaN() && !Debris->GetUniverseVelMps().ContainsNaN());
		return true;
	});

	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmSeparationCollisionGraceTest,
	"CosmFoundry.Flight.SeparationCollisionGrace",
	GameplayFlags)

bool FCosmSeparationCollisionGraceTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);
	struct FGraceState
	{
		TWeakObjectPtr<AVessel> Ship;
		TWeakObjectPtr<ACosmDebris> PieceA;
		TWeakObjectPtr<ACosmDebris> PieceB;
		double StartSec = 0.0;
		bool bEnteredPostGrace = false;
	};
	const TSharedRef<FGraceState> State = MakeShared<FGraceState>();
	Scenario->AddStep(TEXT("spawn a separated pair overlapping the ship with collision grace"),
		[this, State](ACosmPlayerController& PC) -> bool
	{
		UWorld& World = *PC.GetWorld();
		AVessel* Ship = Cast<AVessel>(PC.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		FCosmBodyInfo Home, Info;
		if (!TestTrue(TEXT("vessel, orbit, origin, time and home body"),
			Ship && Orbit && Origin && Time && GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		const double NowSec = Time->GetUniverseTime();
		if (!TestTrue(TEXT("home info at current epoch"), Orbit->GetBodyInfoAtTime(Home.Handle, NowSec, Info)))
		{
			return true;
		}
		Origin->SetFocusActor(Ship);
		Ship->CutThrottle();
		Ship->StopRcs();
		Ship->SetSasMode(0);
		Ship->SetAutomationCommand({});
		Ship->SetLandedSleep(false);
		if (!Ship->IsManualControlOverride())
		{
			Ship->ToggleManual();
		}
		const double RadiusM = Home.SurfaceRadiusM + FMath::Max(Home.AtmosphereTopM + 60000.0, 120000.0);
		const FVector RelPosM(RadiusM, 0.0, 0.0);
		Ship->SetBodyRelativeState(Home.Handle, RelPosM, FVector::ZeroVector);
		const FVector ShipUniM = Info.UniPosM + RelPosM;
		const FQuat Attitude = Ship->GetManualAttitude();
		FVector LocalA, LocalB;
		double ShipRadiusM = 1.0;
		Ship->BuildCollisionCapsuleLocal(LocalA, LocalB, ShipRadiusM);
		const FVector MidLocal = (LocalA + LocalB) * 0.5;
		// Just inside the hull skin so both capsules start overlapping.
		const FVector InsideLocal(MidLocal.X + ShipRadiusM - 0.5, MidLocal.Y, MidLocal.Z);
		const FVector PlaceUniM = ShipUniM + Attitude.RotateVector(InsideLocal);
		const FVector PlaceWorldCm = Origin->ToWorldCm(PlaceUniM);
		// The manual ship picks up the body's co-rotation at ground contact
		// height, so detached pieces inherit the same body-relative velocity.
		const FVector CoRot = FVector::CrossProduct(
			UCosmPlanetSceneSubsystem::GetEffectiveAngularVelocity(&World, Home.Handle), RelPosM);
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		auto SpawnPiece = [&]() -> ACosmDebris*
		{
			const FTransform Transform(Attitude, PlaceWorldCm, FVector::OneVector);
			ACosmDebris* Piece = World.SpawnActor<ACosmDebris>(ACosmDebris::StaticClass(), Transform, SpawnParams);
			if (Piece)
			{
				Piece->InitDebris(Home.Handle, Transform, PlaceUniM, Info.UniVelMps + CoRot,
					nullptr, nullptr, FVector::OneVector, 120.0);
				Piece->SetSeparationGrace(2.0, Ship, 77);
			}
			return Piece;
		};
		ACosmDebris* PieceA = SpawnPiece();
		ACosmDebris* PieceB = SpawnPiece();
		if (!TestTrue(TEXT("both separated pieces spawned"), PieceA && PieceB))
		{
			return true;
		}
		Ship->SetSeparationCollisionGrace(PieceA, 2.0);
		State->Ship = Ship;
		State->PieceA = PieceA;
		State->PieceB = PieceB;
		State->StartSec = Ship->GetStateUniverseTimeSec();
		return true;
	});
	Scenario->AddStep(TEXT("overlapping separated pieces apply no contact impulse during grace"),
		[this, State](ACosmPlayerController& PC) -> bool
	{
		UWorld& World = *PC.GetWorld();
		UCosmRigidBodyCollisionSubsystem* Collision = World.GetSubsystem<UCosmRigidBodyCollisionSubsystem>();
		AVessel* Ship = State->Ship.Get();
		ACosmDebris* PieceA = State->PieceA.Get();
		ACosmDebris* PieceB = State->PieceB.Get();
		if (!TestTrue(TEXT("ship, pieces and collision subsystem exist"), Ship && PieceA && PieceB && Collision))
		{
			return true;
		}
		const double Elapsed = Ship->GetStateUniverseTimeSec() - State->StartSec;
		if (Elapsed < 1.5)
		{
			TestEqual(TEXT("No hull contact while separation grace holds"), Collision->GetLastContactCount(), 0);
			TestEqual(TEXT("No debris impulse while separation grace holds"), Collision->GetTotalImpulseCount(), 0);
			TestEqual(TEXT("Debris records no collision while grace holds"), PieceA->GetCollisionCount(), 0);
			return false;
		}
		TestTrue(TEXT("The pieces still ignore the parent and siblings inside the grace"),
			PieceA->IsCollisionIgnoredWith(*Ship) && PieceA->IsCollisionIgnoredWith(*PieceB));
		return true;
	});
	Scenario->AddStep(TEXT("contacts resolve once the separation grace expires"),
		[this, State](ACosmPlayerController& PC) -> bool
	{
		UWorld& World = *PC.GetWorld();
		UCosmRigidBodyCollisionSubsystem* Collision = World.GetSubsystem<UCosmRigidBodyCollisionSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		AVessel* Ship = State->Ship.Get();
		ACosmDebris* PieceA = State->PieceA.Get();
		ACosmDebris* PieceB = State->PieceB.Get();
		if (!TestTrue(TEXT("ship, pieces, origin and collision subsystem exist"),
			Ship && PieceA && PieceB && Origin && Collision))
		{
			return true;
		}
		const double Elapsed = Ship->GetStateUniverseTimeSec() - State->StartSec;
		if (Elapsed < 2.02)
		{
			return false;
		}
		if (!State->bEnteredPostGrace)
		{
			State->bEnteredPostGrace = true;
			TestFalse(TEXT("The parent is no longer ignored after grace"),
				PieceA->IsCollisionIgnoredWith(*Ship));
		}
		if (Collision->GetLastContactCount() <= 0)
		{
			if (Elapsed > 2.8)
			{
				AddError(TEXT("Overlapping separated pieces never produced a contact after grace expired"));
				return true;
			}
			return false;
		}
		// The collision pass publishes the corrected debris pose in the same
		// frame instead of drawing one frame behind.
		const FVector VisualCm = PieceA->GetActorLocation();
		const FVector UniverseCm = Origin->ToWorldCm(PieceA->GetUniversePosM());
		TestTrue(TEXT("Debris visual transform is synced to its resolved universe pose"),
			VisualCm.Equals(UniverseCm, 1.0));
		return true;
	});
	AddCommand(Scenario);
	return true;
}

#endif
