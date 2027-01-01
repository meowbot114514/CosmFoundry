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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmStageRebuildTest, "CosmFoundry.Part.StageRebuild",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FCosmStageRebuildTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("Test world"), World)) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	AVessel* Ship = World->SpawnActor<AVessel>();
	if (!TestNotNull(TEXT("Stage vessel"), Ship)) { return false; }

	UVesselDefinition* Craft = NewObject<UVesselDefinition>(Ship);
	auto Add = [Craft](FName Id, int32 Stage, double ZM, double DryKg, int32 Parent)
	{
		auto* Part = NewObject<UPartDefinition>(Craft);
		Part->PartId = Id;
		Part->Physics.DryMassKg = DryKg;
		Part->Physics.SizeM = FVector(1.0);
		Part->Visual.MeshScaleM = Part->Physics.SizeM;
		Part->bConfigMigrated = true;
		auto& Mount = Craft->Parts.AddDefaulted_GetRef();
		Mount.Part = Part;
		Mount.Stage = Stage;
		Mount.RelTransform.SetLocation(FVector(0.0, 0.0, ZM * 100.0));
		Mount.Links.InstanceId = FGuid::NewGuid();
		if (Parent != INDEX_NONE) { Mount.Links.ParentId = Craft->Parts[Parent].Links.InstanceId; }
		return Part;
	};

	// The auxiliary tank has the same stage number as the booster, but sits
	// on the retained side of the ring. Stage 0 starts 25% full and 1 at 62.5%.
	Add(TEXT("pod"), 1, 5.0, 300.0, INDEX_NONE)->bIsCommand = true;
	auto* Upper = Add(TEXT("upper"), 1, 3.0, 100.0, 0);
	Upper->Tank.CapacityKg = 400.0;
	Upper->Engine.MaxThrustN = 12000.0;
	auto* Aux = Add(TEXT("upper_aux"), 0, 2.0, 40.0, 1);
	Aux->Tank.CapacityKg = 200.0;
	Add(TEXT("ring"), 0, 0.0, 50.0, 1)->bDecoupler = true;
	auto* Booster = Add(TEXT("booster"), 0, -4.0, 100.0, 3);
	Booster->Tank.CapacityKg = 200.0;
	Booster->Engine.MaxThrustN = 24000.0;
	auto* Jet = Add(TEXT("jet"), 0, -3.0, 20.0, 4);
	Jet->RcsThrustN = 100.0;
	Jet->RcsJetDirections = { FVector::ForwardVector };

	// Simultaneous rings are a single whole-stage event under the current
	// assembler contract. One ring's half-space must not clip the other.
	Aux->bDecoupler = true;
	FCosmDecouplerLink Multi;
	TestTrue(TEXT("Multiple rings resolve"), CosmVesselAssembler::FindStageDecouplerLink(*Craft, 0, Multi));
	TestEqual(TEXT("Both rings and all lower hardware release together"), Multi.ChildPartIndices.Num(), 4);
	Aux->bDecoupler = false;

	Ship->ApplyCraftDefinition(Craft);
	Ship->RestoreStageFuelState(0, {100.0, 250.0});
	Ship->InitializeInUniverse(FVector(100.0, 150.0, 0.0), FVector::ZeroVector, 0.0);
	Ship->SetGroundContact(Ship->GetVelocityReferenceBody(), 175.0, Ship->GetGroundContactClearanceM());
	Ship->SetLandedSleep(true);
	Ship->SetBodyAngularVelocityRadPerSec(FVector(0.0, 0.0, 0.001));
	const double MassBefore = Ship->GetWetMassKg();
	const double FuelBefore = Ship->GetFuelKg();
	const double IxxBefore = Ship->GetInertiaTensorLocalKgM2().GetDiagonal().X;
	TestEqual(TEXT("Warm the attached mass cache"), Ship->GetPartMassStates().Num(), 6);
	Ship->StageVessel();

	AVessel* Child = nullptr;
	for (TActorIterator<AVessel> It(World); It; ++It)
	{
		if (*It != Ship) { Child = *It; break; }
	}
	if (!TestNotNull(TEXT("Released booster"), Child)) { return false; }
	TestFalse(TEXT("Separation wakes a resting parent"), Ship->IsLandedSleeping());
	TestTrue(TEXT("A background booster has a contact sample immediately"), Child->HasGroundContact());
	TestEqual(TEXT("The child starts on the same terrain datum"), Child->GetGroundContactRadiusM(), 175.0);
	TestEqual(TEXT("The child uses its own contact offset after recentering"),
		Child->CaptureSystemsState().GroundContactOffsetM, Child->GetGroundContactClearanceM());
	TestEqual(TEXT("The parent discards the booster contact offset"),
		Ship->CaptureSystemsState().GroundContactOffsetM, Ship->GetGroundContactClearanceM());
	TestFalse(TEXT("The released booster is not clamped"), Child->IsLaunchClamped());
	TestEqual(TEXT("Template stage is unchanged"), Craft->Parts[2].Stage, 0);
	TestEqual(TEXT("Upper stage retains the auxiliary tank"), Ship->GetPartStates().Num(), 3);
	TestEqual(TEXT("The retained tank joins the new stage"), Ship->GetVesselDefinition()->Parts[2].Stage, 1);
	TestEqual(TEXT("No old booster in the active mass cache"), Ship->GetPartMassStates().Num(), 3);
	TestEqual(TEXT("Only the released stage is present"), Child->GetPartMassStates().Num(), 3);
	TestEqual(TEXT("Upper thrust is recomputed"), Ship->MaxThrustN, 12000.0);
	TestEqual(TEXT("Lower thrust belongs to the child"), Child->MaxThrustN, 24000.0);
	TestEqual(TEXT("Retained fuel goes to the next stage"), Ship->GetCurrentStageFuelKg(), 300.0);
	TestEqual(TEXT("Only fuel in released tanks follows the child"), Child->GetCurrentStageFuelKg(), 50.0);
	TestEqual(TEXT("Fuel conservation"), Ship->GetFuelKg() + Child->GetFuelKg(), FuelBefore);
	TestEqual(TEXT("Mass conservation"), Ship->GetWetMassKg() + Child->GetWetMassKg(), MassBefore);
	TArray<double> Masses;
	Ship->GetPartMassKg(Masses);
	const TArray<double> ExpectedMasses = {300.0, 300.0, 140.0, 0.0, 0.0, 0.0};
	TestEqual(TEXT("Only attached hardware contributes to structural loads"), Masses, ExpectedMasses);
	TestTrue(TEXT("Parent wet centre follows the three active parts"),
		FMath::IsNearlyEqual(Ship->CenterOfMassLocalM.Z, 2680.0 / 740.0, 1.e-8));
	TestTrue(TEXT("Upper stage loses the long lever arm"),
		Ship->GetInertiaTensorLocalKgM2().GetDiagonal().X < IxxBefore);
	// 50 kg at +3 m, 150 kg at -1 m, and a 20 kg jet on the wet centre.
	TestTrue(TEXT("Child pitch inertia is about the new centre"),
		FMath::IsNearlyEqual(Child->GetInertiaTensorLocalKgM2().GetDiagonal().X, 600.0 + 220.0 / 6.0, 1.e-7));
	TestTrue(TEXT("The child inherits the planetary rotation"),
		Child->GetBodyAngularVelocityRadPerSec().Equals(Ship->GetBodyAngularVelocityRadPerSec()));
	TestTrue(TEXT("A jet on the child centre has full balanced authority"),
		FMath::IsNearlyEqual(Child->GetRcsAuthority(FVector::ForwardVector), 100.0 / 220.0, 1.e-7));
	const auto& Joints = Child->GetStructureGraph().Joints;
	TestEqual(TEXT("Both booster joints survive"), Joints.Num(), 2);
	for (const auto& Joint : Joints)
	{
		const auto& Parts = Child->GetVesselDefinition()->Parts;
		const FVector Midpoint = 0.5 * (Parts[Joint.ParentIndex].RelTransform.GetLocation()
			+ Parts[Joint.ChildIndex].RelTransform.GetLocation());
		TestTrue(TEXT("Child joint positions use the recentred frame"), Joint.LocalPointCm.Equals(Midpoint, 1.e-6));
	}
	return true;
}

#endif
