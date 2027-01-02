#include "CosmDockingPractice.h"

#include "CosmFlightControlSubsystem.h"
#include "CosmMonitorSubsystem.h"
#include "CosmOrbitSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmVabSubsystem.h"
#include "CosmVesselActor.h"
#include "Engine/World.h"
#include "Misc/CommandLine.h"

bool CosmDockingPractice::Start(ACosmPlayerController& PC, bool bFar, FString& Error)
{
	UWorld& World = *PC.GetWorld();
	auto* Monitor = World.GetSubsystem<UCosmMonitorSubsystem>();
	auto* Vab = World.GetSubsystem<UCosmVabSubsystem>();
	auto* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
	auto* Flight = World.GetSubsystem<UCosmFlightControlSubsystem>();
	if (!Monitor || !Vab || !Orbit || !Flight) { Error = TEXT("Flight services unavailable"); return false; }
	const int32 Index = Monitor->Runtime.Tasks.IndexOfByPredicate([](const CosmObjectives::FTask& Task)
	{
		return Task.bDockingPair && Task.Id == TEXT("d01");
	});
	if (Index == INDEX_NONE) { Error = TEXT("D01 mission unavailable"); return false; }
	if (!Vab->EnterVab(&PC)) { Error = TEXT("Cannot enter hangar"); return false; }
	if (!Vab->LoadCatalogCraft(TEXT("cosmfoundry.base:d01_dock")) || Vab->HasErrors())
	{
		Vab->ExitVab(false);
		Error = TEXT("Check the D01 stock craft");
		return false;
	}
	Vab->StartLaunch();
	auto* Ship = Cast<AVessel>(PC.GetPawn());
	FCosmBodyInfo Body;
	if (Vab->IsInVab() || !Ship || !Ship->GetVesselDefinition()
		|| !Orbit->GetBodyInfo(Ship->GetVelocityReferenceBody(), Body) || Body.GM <= 0.)
	{
		Error = TEXT("D01 launch failed");
		return false;
	}
	Ship->RestoreStageFuelState(1, {0., 5000.});
	TArray<FCosmDockingPort> Ports;
	Ship->GetDockingPorts(Ports);
	if (Ports.Num() != 1) { Error = TEXT("Expected one active D01 port"); return false; }

	auto* Target = World.SpawnActor<AVessel>();
	if (!Target) { Error = TEXT("Could not spawn target"); return false; }
	auto* Craft = NewObject<UVesselDefinition>(Target);
	Craft->Parts = Ship->GetVesselDefinition()->Parts;
	Target->ApplyCraftDefinition(Craft);
	Target->RestoreStageFuelState(1, {0., 5000.});
	const double R = Body.SurfaceRadiusM + 220000.;
	const FVector P(R, 0., 0.), V(0., FMath::Sqrt(Body.GM / R), 0.);
	const double Outer = R + (bFar ? 3500. : 0.);
	const FQuat Phase(FVector::UpVector, bFar ? .008 : 0.);
	const FVector TP = Phase.RotateVector(FVector(Outer, 0., 0.));
	const FVector TV = Phase.RotateVector(FVector(0., FMath::Sqrt(Body.GM / Outer), 0.));
	if (!Target->ForceRailsStateAround(Body.Handle, Body.UniPosM + TP, TV))
	{
		Target->Destroy();
		Error = TEXT("Invalid target orbit");
		return false;
	}
	Target->SetActorRotation(FQuat(FVector::ForwardVector, UE_DOUBLE_PI));
	const double Offset = bFar ? 0. : 2. * Ports[0].PositionLocalM.Z + 75.;
	Ship->SetBodyRelativeState(Body.Handle, P - FVector::UpVector * Offset, V);
	Ship->AlignToLaunchPad(FVector::UpVector, FVector::ForwardVector);
	Ship->SetRcsEnabled(true);
	PC.SetNavigationVesselTarget(Target);
	Monitor->Run(Index);
	if (Monitor->Runtime.Tasks[Index].Status != CosmObjectives::EStatus::Running)
	{
		Error = Monitor->Message;
		return false;
	}
	// The controller normally publishes the possessed ship on its next tick.
	Flight->SetWarpVessel(Ship);
	// -CosmDockManual starts the same close-range practice but hands the ship
	// over immediately: stopping the rendezvous task leaves SAS in stability,
	// RCS enabled and the ship coasting at the initial separation.
	if (!Flight->StartRendezvous(*Ship, Target, true, Error)) { return false; }
	if (FParse::Param(FCommandLine::Get(), TEXT("CosmDockManual"))) { Flight->CancelRendezvous(*Ship); }
	return true;
}
