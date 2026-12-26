#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "CosmAscentTask.h"
#include "CosmDocking.h"
#include "CosmFlightControlSubsystem.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselSystems.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmDockCraftTest, "CosmFoundry.Flight.D01DockCraft", GameplayFlags)

bool FCosmDockCraftTest::RunTest(const FString& Parameters)
{
	struct FLaunch
	{
		FCosmBodyInfo Home;
		double PadRadiusM = 0.0;
		bool bLiftedOff = false;
	};
	const auto Launch = MakeShared<FLaunch>();
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("load the D01 craft in the VAB and launch"), [this, Launch](ACosmPlayerController& PC)
	{
		auto* Vab = PC.GetWorld()->GetSubsystem<UCosmVabSubsystem>();
		if (!GetHomeBody(*this, *PC.GetWorld(), Launch->Home) || !TestNotNull(TEXT("VAB"), Vab)
			|| !TestTrue(TEXT("Enter VAB"), Vab->EnterVab(&PC))
			|| !TestTrue(TEXT("Load stock D01 craft"), Vab->LoadCatalogCraft(TEXT("cosmfoundry.base:d01_dock")))
			|| !TestFalse(TEXT("D01 passes VAB checks"), Vab->HasErrors())) { return true; }
		TestEqual(TEXT("Booster and crew vehicle"), Vab->GetStageCount(), 2);
		Vab->StartLaunch();
		return true;
	});
	Scenario->AddStep(TEXT("wait for the deck and engage ascent guidance"), [this, Launch](ACosmPlayerController& PC)
	{
		auto* Ship = Cast<AVessel>(PC.GetPawn());
		auto* Control = PC.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>();
		if (!TestNotNull(TEXT("Pad vessel"), Ship) || !TestNotNull(TEXT("Flight control"), Control)) { return true; }
		FVector P, V;
		if (!Ship->HasGroundContact() || !Ship->GetBodyRelativeState(Launch->Home.Handle, P, V)
			|| (V - (Ship->GetBodyAngularVelocityRadPerSec() ^ P)).Size() >= 1.0) { return false; }
		Launch->PadRadiusM = P.Size();
		FString Error;
		if (!Control->StartAscent(*Ship, Error)) { AddError(Error); }
		return true;
	});
	Scenario->AddStep(TEXT("verify the actual orbital stage can dock and supply fuel"), [this, Launch](ACosmPlayerController& PC)
	{
		auto* Ship = Cast<AVessel>(PC.GetPawn());
		if (!TestNotNull(TEXT("Orbital vessel"), Ship)) { return true; }
		const auto& Task = PC.GetWorld()->GetSubsystem<UCosmFlightControlSubsystem>()->ReadState(Ship).Ascent;
		if (!TestTrue(TEXT("D01 ascent started"), Task.IsSet())) { return true; }
		if (!Launch->bLiftedOff && Ship->GetManualRelPosM().Size() > Launch->PadRadiusM + 5.0)
		{
			Launch->bLiftedOff = true;
			PC.CosmWarp(3);
		}
		if (Task->IsRunning()) { return false; }
		PC.CosmWarp(0);
		if (!TestTrue(FString::Printf(TEXT("D01 reached orbit: %s"), *Task->Reason),
			Task->Phase == ECosmAscentPhase::Orbit)) { return true; }

		FOrbitalElements Orbit;
		FCosmBodyHandle Frame;
		TestTrue(TEXT("Bound home orbit above the atmosphere"), Ship->GetOrbitElements(Orbit, Frame)
			&& Frame == Launch->Home.Handle && Orbit.SemiMajorAxisM > 0.0 && Orbit.Eccentricity < 1.0
			&& Orbit.SemiMajorAxisM * (1.0 - Orbit.Eccentricity) > Launch->Home.SurfaceRadiusM + Launch->Home.AtmosphereTopM);
		TestEqual(TEXT("The booster separated"), Ship->GetCurrentStage(), 1);
		TestTrue(TEXT("Fuel available for RCS and transfer"), Ship->GetCurrentStageFuelKg() > 100.0);
		TestTrue(TEXT("Charged and able to recharge"), Ship->GetChargeEC() > 0.0 && Ship->GetElectricalBus().SolarECPerSec > 0.0);
		Ship->SetRcsEnabled(true);
		for (FVector Axis : {FVector::ForwardVector, FVector::RightVector, FVector::UpVector})
		{
			const FVector WorldAxis = Ship->GetPhysicsAttitude().RotateVector(Axis);
			TestTrue(TEXT("RCS can translate along both signs of each body axis"),
				Ship->GetRcsAuthority(WorldAxis) > 1.e-5 && Ship->GetRcsAuthority(-WorldAxis) > 1.e-5);
		}

		TArray<FCosmDockingPort> Ports;
		Ship->GetDockingPorts(Ports);
		if (!TestEqual(TEXT("One free docking port on the retained stage"), Ports.Num(), 1)) { return true; }
		const FCosmDockingPort& Port = Ports[0];
		FVector A, B;
		double RadiusM;
		TestTrue(TEXT("The M port faces forward and clears the collision envelope"),
			Port.Size == TEXT("docking_m") && Port.NormalLocal.Equals(FVector::UpVector)
			&& Ship->BuildCollisionCapsuleLocal(A, B, RadiusM)
			&& Port.PositionLocalM.Z >= FMath::Max(A.Z, B.Z) + RadiusM - 1.e-4);
		AddInfo(FString::Printf(TEXT("D01 stage %d, fuel %.1f kg, charge %.1f EC, port %s m"),
			Ship->GetCurrentStage(), Ship->GetCurrentStageFuelKg(), Ship->GetChargeEC(), *Port.PositionLocalM.ToString()));
		return true;
	}, 240.0);
	AddCommand(Scenario);
	return true;
}

#endif
