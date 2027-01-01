#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "CosmVesselAssembler.h"
#include "Engine/StaticMesh.h"
#include "Misc/ScopeExit.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmEnginePlumeTest, "CosmFoundry.Flight.EnginePlumes", GameplayFlags)

bool FCosmEnginePlumeTest::RunTest(const FString& Parameters)
{
	auto* Scenario = new FGameplayScenario(*this);
	Scenario->AddStep(TEXT("fire the three booster engines in free flight"),
		[this](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		FCosmBodyInfo Home;
		if (!TestNotNull(TEXT("Player ship"), Ship) || !GetHomeBody(*this, *Controller.GetWorld(), Home))
		{
			return true;
		}
		Ship->ApplyCraftDefinition(CosmVesselAssembler::CreateDemoRocket(Ship));
		Ship->SetAutomationCommand({});
		Ship->SetLandedSleep(false);
		Ship->SetSasMode(0);
		if (!Ship->IsManualControlOverride()) { Ship->ToggleManual(); }
		const double RadiusM = Home.SurfaceRadiusM + Home.AtmosphereTopM + 60000.0;
		Ship->SetBodyRelativeState(Home.Handle, FVector(RadiusM, 0.0, 0.0),
			FVector(0.0, FMath::Sqrt(Home.GM / RadiusM), 0.0));
		Ship->SetPilotThrottle(0.25);
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Pressed, 1.0f));
		return true;
	});

	auto CheckBurn = [this](AVessel& Ship, int32 Count, double HalfHeightCm)
	{
		UInstancedStaticMeshComponent* Plumes = nullptr;
		for (auto* Batch : TInlineComponentArray<UInstancedStaticMeshComponent*>(&Ship))
		{
			if (Batch->ComponentHasTag(TEXT("Cosm.Plume.Outer"))) { Plumes = Batch; }
		}
		if (!TestNotNull(TEXT("Exhaust batch created"), Plumes)
			|| !TestEqual(TEXT("Only the firing stage has plumes"), Plumes->GetInstanceCount(), Count))
		{
			return;
		}
		TestTrue(TEXT("Exhaust cannot collide"), Plumes->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		TestTrue(TEXT("Plume and visible engines share the same frame"), Plumes->GetAttachParent() == Ship.BodyMesh);
		const double RootZ = Plumes->GetStaticMesh()->GetBoundingBox().Min.Z;
		int32 Seen = 0;
		for (const auto& Row : Ship.GetStepForceRecords())
		{
			if (Row.Source != CosmStructure::ECosmLoadSource::Engine) { continue; }
			const int32 MeshIndex = Ship.PartMeshPartIndices.IndexOfByKey(Row.PartIndex);
			if (!TestTrue(TEXT("Firing engine still attached"), Ship.PartMeshes.IsValidIndex(MeshIndex))) { return; }
			FTransform Pose;
			if (!TestTrue(TEXT("One plume per engine row"), Plumes->GetInstanceTransform(Seen, Pose))) { return; }
			++Seen;
			const FVector Outward = -Row.ForceLocalN.GetSafeNormal();
			TestTrue(TEXT("Plume follows the actual gimballed thrust axis"),
				Pose.GetUnitAxis(EAxis::Z).Equals(Outward, 0.0001));
			const FVector ExitCm = Ship.PartMeshes[MeshIndex]->GetRelativeLocation() + Outward * HalfHeightCm;
			TestTrue(TEXT("Plume root stays on the rendered bell while the cone changes length"),
				Pose.TransformPosition(FVector(0.0, 0.0, RootZ)).Equals(ExitCm, 0.1));
		}
		TestEqual(TEXT("Engine rows"), Seen, Count);
	};

	Scenario->AddStep(TEXT("verify gimballed exhaust and release the lit booster"),
		[this, CheckBurn](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		// The production closed-loop nozzle tracks the rate command; with a held
		// pitch stick it peaks at ~0.5 deg (0.009 rad) before the hull reaches the
		// commanded rate, so accept any visible deflection rather than the old
		// open-loop 5 deg target.
		if (!Ship || Ship->GetLastAppliedThrustN() <= 0.0 || Ship->GetEngineGimbalDeflectionRad().Size() < 0.005)
		{
			return false;
		}
		CheckBurn(*Ship, 3, 100.0);
		Controller.InputKey(FInputKeyEventArgs::CreateSimulated(EKeys::Up, IE_Released, 0.0f));
		Ship->StageVessel();
		TestEqual(TEXT("Upper stage engaged"), Ship->GetCurrentStage(), 1);
		for (auto* Batch : TInlineComponentArray<UInstancedStaticMeshComponent*>(Ship))
		{
			TestEqual(TEXT("No stale booster flames during rebuild"), Batch->GetInstanceCount(), 0);
		}
		Ship->SetPilotThrottle(1.0);
		return true;
	});

	Scenario->AddStep(TEXT("verify new nozzle and cut thrust"),
		[this, CheckBurn](ACosmPlayerController& Controller)
	{
		AVessel* Ship = Cast<AVessel>(Controller.GetPawn());
		if (!Ship || Ship->GetLastAppliedThrustN() <= 0.0) { return false; }
		CheckBurn(*Ship, 1, 80.0);
		Ship->CutThrottle();
		for (auto* Batch : TInlineComponentArray<UInstancedStaticMeshComponent*>(Ship))
		{
			TestEqual(TEXT("Cut hides both flame layers immediately"), Batch->GetInstanceCount(), 0);
		}
		return true;
	});
	AddCommand(Scenario);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmEngineBatchTest, "CosmFoundry.Vessel.EngineBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmEngineBatchTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Engine batch world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AVessel* Ship = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Test ship"), Ship)) { return false; }
	UVesselDefinition* Design = NewObject<UVesselDefinition>(Ship);
	UPartDefinition* Engine = NewObject<UPartDefinition>(Design);
	Engine->Engine.MaxThrustN = 12000.0;
	for (int32 Index = 0; Index < 300; ++Index)
	{
		auto& Mount = Design->Parts.AddDefaulted_GetRef();
		Mount.Part = Engine;
		Mount.Stage = Index % 2;
		Mount.RelTransform.SetLocation(FVector(100.0 * Index, 0.0, -200.0 * Mount.Stage));
	}
	TArray<UStaticMeshComponent*> Meshes;
	TArray<int32> Stages;
	TMap<int32, CosmVesselAssembler::FEngineVisual> Visuals;
	CosmVesselAssembler::BuildPartVisuals(Ship, Ship->BodyMesh, *Design, 1, Meshes, Stages, nullptr, &Visuals);
	TestEqual(TEXT("Every retained engine has an individual binding"), Visuals.Num(), 150);
	TestTrue(TEXT("Engines span several shared batches"), Meshes.Num() >= 2 && Meshes.Num() < Visuals.Num());
	for (const auto& Entry : Visuals)
	{
		const auto* Batch = Cast<UInstancedStaticMeshComponent>(Entry.Value.Mesh.Get());
		FTransform Pose;
		if (!TestTrue(TEXT("Live instance in the correct batch"),
			Batch && Batch->GetInstanceTransform(Entry.Value.InstanceIndex, Pose))) { return false; }
		const FVector Position = (Pose * Batch->GetRelativeTransform()).GetLocation();
		const auto& Mount = Design->Parts[Entry.Key];
		TestTrue(TEXT("Nozzle mount uses the retained part location, not the batch centre"),
			Mount.Stage == 1 && Position.Equals(Mount.RelTransform.GetLocation(), 0.01));
	}
	return true;
}

#endif
