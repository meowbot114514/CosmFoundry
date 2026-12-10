#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "CosmSurfaceRocket.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSurfaceRocketBatchStageTest, "CosmFoundry.Part.SurfaceRocketBatchStage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmSurfaceRocketBatchStageTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Surface test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	ACosmSurfaceRocket* Rocket = World->SpawnActor<ACosmSurfaceRocket>();
	if (!TestNotNull(TEXT("Surface rocket"), Rocket))
	{
		return false;
	}
	UVesselDefinition* Design = NewObject<UVesselDefinition>(Rocket);
	UPartDefinition* Tank = NewObject<UPartDefinition>(Design);
	Tank->Tank.CapacityKg = 10.0;
	constexpr int32 PartCount = 300;
	for (int32 Index = 0; Index < PartCount; ++Index)
	{
		FCosmVesselPartInstance& Part = Design->Parts.AddDefaulted_GetRef();
		Part.Part = Tank;
		Part.Stage = Index & 1;
		Part.RelTransform.SetLocation(FVector(Index * 100, 0, Part.Stage * 300));
	}
	Rocket->ApplyCraftDefinition(Design);
	Rocket->RestoreStageFuelState({500.0, 321.0});
	TInlineComponentArray<UInstancedStaticMeshComponent*> Before(Rocket);
	Rocket->StageRocket();
	TestEqual(TEXT("Upper stage remains active"), Rocket->GetCurrentStage(), 1);
	TestEqual(TEXT("Upper propellant preserved"), Rocket->GetFuelKg(), 321.0);
	TestEqual(TEXT("Upper part count"), Rocket->GetStats().PartCount, PartCount / 2);
	TInlineComponentArray<UInstancedStaticMeshComponent*> After(Rocket);
	TestTrue(TEXT("Released batches removed from the surface rocket"), After.Num() > 0 && After.Num() < Before.Num());
	TSet<int32> Visible;
	bool bUpperOnly = true;
	for (const UInstancedStaticMeshComponent* Mesh : After)
	{
		TestTrue(TEXT("The retained batch stayed registered"), Mesh->IsRegistered() && Before.Contains(Mesh));
		TestTrue(TEXT("Surface contact still belongs to the rocket"), Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
		for (int32 I = 0; I < Mesh->GetInstanceCount(); ++I)
		{
			FTransform WorldTransform;
			Mesh->GetInstanceTransform(I, WorldTransform, true);
			const FVector Location = WorldTransform.GetLocation();
			const int32 Index = FMath::RoundToInt(Location.X / 100.0);
			bUpperOnly &= Design->Parts.IsValidIndex(Index) && Design->Parts[Index].Stage == 1
				&& Design->Parts[Index].RelTransform.GetLocation().Equals(Location, 0.01);
			Visible.Add(Index);
		}
	}
	TestTrue(TEXT("Only the upper stage instances remain at their authored positions"), bUpperOnly);
	TestEqual(TEXT("All upper-stage parts have visuals"), Visible.Num(), PartCount / 2);
	return true;
}

#endif
