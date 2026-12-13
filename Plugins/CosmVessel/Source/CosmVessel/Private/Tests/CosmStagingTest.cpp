#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/InstancedStaticMeshComponent.h"
#include "CosmDebris.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/ScopeExit.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmLargeVesselReleaseTest, "CosmFoundry.Part.LargeVesselRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmLargeVesselReleaseTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World))
	{
		return false;
	}
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AVessel* Parent = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Parent vessel"), Parent))
	{
		return false;
	}
	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Parent);
	UPartDefinition* Tank = NewObject<UPartDefinition>(Craft);
	Tank->PartId = TEXT("test_tank");
	Tank->Tank.CapacityKg = 1.0;
	UPartDefinition* Ring = NewObject<UPartDefinition>(Craft);
	Ring->PartId = TEXT("test_ring");
	Ring->bDecoupler = true;
	Ring->Tint = FLinearColor::Blue;

	constexpr int32 StageSize = 2500;
	for (int32 I = 0; I < StageSize; ++I)
	{
		for (int32 Stage = 0; Stage < 4; ++Stage)
		{
			FCosmVesselPartInstance& Part = Craft->Parts.AddDefaulted_GetRef();
			// Stage 0 has many simultaneous decouplers. Stage 1 releases plain
			// debris. Stage 2 has one decoupler. Stage 3 is the retained payload.
			Part.Part = ((Stage == 0 && I % 5 == 0) || (Stage == 2 && I == 0)) ? Ring : Tank;
			Part.Stage = Stage;
			Part.RelTransform = FTransform(FRotator(5, I % 90, -3),
				FVector((I % 50) * 200, (I / 50) * 200, Stage * 300),
				FVector(0.5, 1.0, 1.5));
		}
	}
	Parent->ApplyCraftDefinition(Craft);
	Parent->RestoreStageFuelState(0, { 123.0, 54.0, 321.0, 14.0 });
	Parent->SetActorRotation(FRotator(-20, 25, 12));
	const FVector InitialVelocity(120, 30, 20);
	Parent->InitializeInUniverse(FVector(100, 150, 0), InitialVelocity, 0.0);
	TestEqual(TEXT("Original active parts"), Parent->Stats.PartCount, StageSize * 4);
	TestTrue(TEXT("Repeated parts share visual batches"), Parent->PartMeshes.Num() < 100);
	const UCosmPartModule* PayloadModule = Parent->GetPartModules()[3];
	// Each release recoils the parent, so the expected child velocity is built
	// from the parent state at that moment, not from the initial state.
	auto ExpectedChildVelocity = [Parent]()
	{
		return Parent->GetUniverseVelMps()
			+ Parent->GetActorTransform().TransformVectorNoScale(FVector(0.0, 0.0, -1.5));
	};
	AddExpectedMessage(TEXT("SpawnActor failed because we are in the process of tearing down the world"),
		ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 2);
	for (int32 Stage = 0; Stage < 3; ++Stage)
	{
		if (Stage < 2)
		{
			// Let the engine reject the coupled child, then reject the second
			// debris batch after a successful spawn. Both releases can be retried.
			const double FuelBefore = Parent->GetFuelKg();
			const FDelegateHandle Spawned = World->AddOnActorSpawnedHandler(
				FOnActorSpawned::FDelegate::CreateLambda([World](AActor* Actor)
				{
					if (Actor->IsA<ACosmDebris>())
					{
						World->bIsTearingDown = true;
					}
				}));
			World->bIsTearingDown = Stage == 0;
			Parent->StageVessel();
			World->bIsTearingDown = false;
			World->RemoveOnActorSpawnedHandler(Spawned);
			TestEqual(TEXT("Spawn failure keeps the original stage"), Parent->GetCurrentStage(), Stage);
			TestEqual(TEXT("Spawn failure keeps the fuel"), Parent->GetFuelKg(), FuelBefore);
			TestFalse(TEXT("Partial debris release rolled back"), !!TActorIterator<ACosmDebris>(World));
		}
		FCosmDecouplerLink StageLink;
		const bool bCoupledRelease = CosmVesselAssembler::FindStageDecouplerLink(
			*Parent->GetVesselDefinition(), Stage, StageLink);
		const FVector ChildVelocity = ExpectedChildVelocity();
		const double Before = FPlatformTime::Seconds();
		Parent->StageVessel();
		AddInfo(FString::Printf(TEXT("10k craft release %d: %.2f ms"), Stage,
			(FPlatformTime::Seconds() - Before) * 1000.0));
		TestEqual(TEXT("Release advanced exactly one stage"), Parent->GetCurrentStage(), Stage + 1);
		TestEqual(TEXT("Parent active parts"), Parent->Stats.PartCount, (3 - Stage) * StageSize);
		TestTrue(TEXT("Retained module keeps its runtime identity"), Parent->GetPartModules().Contains(PayloadModule));
		const double ExpectedFuel[] = {389.0, 335.0, 14.0};
		TestEqual(TEXT("Parent remaining propellant"), Parent->GetFuelKg(), ExpectedFuel[Stage]);
		int32 Children = 0;
		double ChildFuel = 0;
		bool bMatchedReleaseVelocity = false;
		for (TActorIterator<AVessel> It(World); It; ++It)
		{
			if (*It == Parent)
			{
				continue;
			}
			++Children;
			ChildFuel += It->GetFuelKg();
			TestEqual(TEXT("Each child contains just one released stage"), It->Stats.PartCount, StageSize);
			bMatchedReleaseVelocity |= It->GetUniverseVelMps().Equals(ChildVelocity, 1.e-6);
			const double ExpectedZ = It->GetFuelKg() == 123.0 ? 0.0 : 600.0;
			bool bOwnStageOnly = true;
			for (const FCosmVesselPartInstance& Part : It->GetVesselDefinition()->Parts)
			{
				bOwnStageOnly &= Part.Stage == 0 && Part.RelTransform.GetLocation().Z == ExpectedZ;
			}
			TestTrue(TEXT("No previous or future hardware appears in the child"), bOwnStageOnly);
		}
		if (bCoupledRelease)
		{
			TestTrue(TEXT("A child leaves with the local separation impulse"), bMatchedReleaseVelocity);
		}
		TestEqual(TEXT("One child per coupled release"), Children, Stage == 2 ? 2 : 1);
		TestEqual(TEXT("Children inherit the exact released fuel"), ChildFuel, Stage == 2 ? 444.0 : 123.0);
	}

	int32 DebrisBodies = 0;
	TSet<int32> DebrisParts;
	bool bAllTransformsMatch = true;
	for (TActorIterator<ACosmDebris> It(World); It; ++It)
	{
		++DebrisBodies;
		const auto* Mesh = Cast<UInstancedStaticMeshComponent>(It->GetRootComponent());
		if (!TestNotNull(TEXT("Each debris batch kept its mesh instances"), Mesh))
		{
			return false;
		}
		for (int32 Index = 0; Index < Mesh->GetInstanceCount(); ++Index)
		{
			FTransform Actual;
			Mesh->GetInstanceTransform(Index, Actual, true);
			const FVector LocalCm = Parent->GetActorTransform().InverseTransformPosition(Actual.GetLocation());
			const int32 PartNumber = FMath::RoundToInt(LocalCm.X / 200.0) +
				50 * FMath::RoundToInt(LocalCm.Y / 200.0);
			const int32 DefinitionIndex = PartNumber * 4 + 1;
			bAllTransformsMatch &= Craft->Parts.IsValidIndex(DefinitionIndex) &&
				Actual.Equals(Craft->Parts[DefinitionIndex].RelTransform * Parent->GetActorTransform(), 0.01);
			DebrisParts.Add(PartNumber);
		}
	}
	TestTrue(TEXT("Uncoupled stage uses a bounded number of debris bodies"), DebrisBodies > 0 && DebrisBodies < 25);
	TestEqual(TEXT("Every released debris part remains visible"), DebrisParts.Num(), StageSize);
	TestTrue(TEXT("Debris keeps world position, rotation and scale at the split"), bAllTransformsMatch);
	Parent->StageVessel();
	TestEqual(TEXT("Last stage remains attached"), Parent->GetCurrentStage(), 3);
	return true;
}

#endif
