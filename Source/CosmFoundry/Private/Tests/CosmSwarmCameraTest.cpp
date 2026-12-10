#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Camera/CameraComponent.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/InputComponent.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlayerController.h"
#include "CosmSessionSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmVesselActor.h"
#include "CosmVesselAssembler.h"
#include "CosmVesselSimulationSubsystem.h"
#include "Engine/Engine.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"
#include "Kismet/GameplayStatics.h"

namespace
{
	bool OpenCameraTestMap(ACosmPlayerController& PC)
	{
		for (int32 I = 0; PC.InputComponent && I < PC.InputComponent->GetNumActionBindings(); ++I)
		{
			const auto& Binding = PC.InputComponent->GetActionBinding(I);
			if (Binding.GetActionName() == TEXT("ToggleOrbitMap") && Binding.KeyEvent == IE_Pressed)
			{
				Binding.ActionDelegate.Execute(FKey());
				return PC.IsMapMode();
			}
		}
		return false;
	}

	struct FVesselCameraSample
	{
		double ArmCm;
		FVector SocketCm;
		FTransform ComponentLocal;
		FTransform ViewLocal;
	};

	FVesselCameraSample ReadCameraSample(const AVessel& Vessel, const APlayerCameraManager& Manager)
	{
		const FTransform Ship = Vessel.GetActorTransform();
		const FTransform View(Manager.GetCameraRotation(), Manager.GetCameraLocation());
		return { Vessel.CameraBoom->TargetArmLength, Vessel.CameraBoom->SocketOffset,
			Vessel.Camera->GetComponentTransform().GetRelativeTransform(Ship), View.GetRelativeTransform(Ship) };
	}

	class FCompareSwarmCamera final : public IAutomationLatentCommand
	{
	public:
		explicit FCompareSwarmCamera(FAutomationTestBase& InTest) : Test(InTest) {}

		bool Update() override
		{
			ACosmPlayerController* PC = nullptr;
			for (const FWorldContext& Context : GEngine->GetWorldContexts())
			{
				if (Context.WorldType == EWorldType::Game && Context.World() && Context.World()->HasBegunPlay())
				{
					PC = Cast<ACosmPlayerController>(Context.World()->GetFirstPlayerController());
				}
			}
			if (!PC || !PC->PlayerCameraManager || (bTravelRequested && PC->GetWorld() == PreviousWorld.Get()))
			{
				if (FPlatformTime::Seconds() > Deadline)
				{
					Test.AddError(TEXT("Timed out waiting for the game camera"));
					return true;
				}
				return false;
			}
			UWorld& World = *PC->GetWorld();
			if (!bTravelRequested)
			{
				// Start both selections in a fresh flight world, including when
				// the previous gameplay test left the player at a surface base.
				PreviousWorld = &World;
				bTravelRequested = true;
				auto* Session = World.GetGameInstance()->GetSubsystem<UCosmSessionSubsystem>();
				Session->bSurfaceMode = false;
				Session->Landing = FCosmLandingSite{};
				Session->FlightHandoff = FCosmFlightHandoff{};
				Session->HandoffCraft = nullptr;
				Session->SpaceTimeSec = 0.0;
				UGameplayStatics::OpenLevel(&World, TEXT("/Engine/Maps/Entry"));
				return false;
			}
			auto* Swarm = World.GetSubsystem<UCosmVesselSimulationSubsystem>();
			if (Step == 0)
			{
				if (!Cast<AVessel>(PC->GetPawn()))
				{
					PC->CosmPossessVessel();
				}
				Original = Cast<AVessel>(PC->GetPawn());
				if (!Test.TestNotNull(TEXT("Original flight vessel"), Original.Get()) || !Swarm)
				{
					return true;
				}
				Body = Original->GetVelocityReferenceBody();
				auto* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
				const double Now = World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
				FCosmBodyInfo Parent;
				if (!Test.TestTrue(TEXT("Current orbital reference body"), Orbit->GetBodyInfoAtTime(Body, Now, Parent)))
				{
					return true;
				}
				Definition = CosmVesselAssembler::CreateSignalSatellite(&World);
				if (!Test.TestTrue(TEXT("Signal craft has staged hardware"), Definition && Definition->Parts.Num() >= 2))
				{
					return true;
				}
				for (int32 Index = 1; Index < Definition->Parts.Num(); ++Index)
				{
					Definition->Parts[Index].Stage = 1;
				}
				UPartDefinition* Tank = NewObject<UPartDefinition>(Definition);
				Tank->Tank.CapacityKg = 100.0;
				auto& TankInstance = Definition->Parts.AddDefaulted_GetRef();
				TankInstance.Part = Tank;
				TankInstance.Stage = 1;
				const double RadiusM = Parent.SurfaceRadiusM + 300000.0;
				Elements.SemiMajorAxisM = RadiusM;
				Elements.Eccentricity = 0.0;
				Elements.EpochTimeSec = Now;
				State.CurrentStage = 1;
				State.StageFuelKg = { 0.0, 57.0 };
				State.ActorRotation = FRotator(4.0, 12.0, 5.0);
				State.SasMode = static_cast<uint8>(ECosmVesselSasMode::Stability);
				State.SasHoldRotation = State.ActorRotation;
				Normal = World.SpawnActorDeferred<AVessel>(AVessel::StaticClass(), FTransform::Identity);
				if (!Test.TestNotNull(TEXT("Ordinary vessel spawned"), Normal.Get()))
				{
					return true;
				}
				Normal->SetVesselDefinition(Definition);
				Normal->FinishSpawning(FTransform::Identity);
				const FVector PosM = Parent.UniPosM + FVector(RadiusM, 0, 0);
				const FVector VelMps(0, FMath::Sqrt(Parent.GM / RadiusM), 0);
				Normal->InitializeInUniverse(PosM, VelMps, Now);
				if (!Test.TestTrue(TEXT("Ordinary vessel starts on orbit"), Normal->ForceRailsStateAround(Body, PosM, VelMps)))
				{
					return true;
				}
				Normal->ApplyRuntimeState(State);
				PC->SetControlRotation(FRotator(-15.0, 42.0, 0.0));
				if (!Test.TestTrue(TEXT("Open the map for ordinary selection"), OpenCameraTestMap(*PC)))
				{
					return true;
				}
				PC->SwitchToVesselFromMap(Normal.Get());
			}
			if (Step == 3)
			{
				// Create the record only when needed, so proximity promotion cannot
				// turn this into a comparison between two already-active actors.
				Elements.EpochTimeSec = World.GetSubsystem<UCosmTimeSubsystem>()->GetUniverseTime();
				Id = Swarm->AddRecord(Definition, Elements, Body, {}, true, false);
				Swarm->FindRecord(Id)->RuntimeState = State;
				PC->SetControlRotation(FRotator(-15.0, 42.0, 0.0));
				if (!Test.TestTrue(TEXT("Open the map for record selection"), OpenCameraTestMap(*PC)))
				{
					return true;
				}
				PC->CosmSwarmFocus(Id);
			}
			AVessel* Vessel = Cast<AVessel>(PC->GetPawn());
			const AVessel* Expected = Step < 3 ? Normal.Get() : Swarm->FindRecord(Id)->ActiveActor.Get();
			if (!Test.TestTrue(TEXT("Selection possesses and views the chosen ship"), Vessel && Vessel == Expected &&
				PC->GetViewTarget() == Vessel && World.GetSubsystem<UCosmOriginSubsystem>()->GetFocusActor() == Vessel))
			{
				return true;
			}
			const FVesselCameraSample Sample = ReadCameraSample(*Vessel, *PC->PlayerCameraManager);
			Test.TestTrue(TEXT("Engine-less craft keeps its reference frame and rails"),
				Vessel->IsOnRails() && Vessel->GetVelocityReferenceBody() == Body);
			Test.TestEqual(TEXT("Current stage survives selection"), Vessel->CurrentStage, 1);
			Test.TestEqual(TEXT("Remaining fuel survives selection"), Vessel->GetFuelKg(), 57.0);
			if (Step % 3 == 0)
			{
				FVector PosM = FVector::ZeroVector, VelMps = FVector::ZeroVector;
				Test.TestTrue(TEXT("Both selections start at the same body-relative position"),
					Vessel->GetBodyRelativeState(Body, PosM, VelMps) &&
					PosM.Equals(FVector(Elements.SemiMajorAxisM, 0, 0), 0.02));
				if (Step == 0)
				{
					ReferenceVelocityMps = VelMps;
				}
				else
				{
					Test.TestTrue(TEXT("Both selections have the same body-relative velocity"),
						VelMps.Equals(ReferenceVelocityMps, 0.001));
				}
				Test.TestTrue(TEXT("Restored SAS is active"), Vessel->GetSasMode() == ECosmVesselSasMode::Stability);
				PC->CosmSas(0);
			}
			Test.TestFalse(TEXT("The same controller command disables SAS"), Vessel->IsSasEnabled());
			if (Step < 3)
			{
				Reference[Step] = Sample;
			}
			else
			{
				const FVesselCameraSample& Other = Reference[Step - 3];
				Test.AddInfo(FString::Printf(TEXT("Map switch frame %d: camera component delta %.3f cm, player view delta %.3f cm"),
					Step - 3, FVector::Dist(Sample.ComponentLocal.GetLocation(), Other.ComponentLocal.GetLocation()),
					FVector::Dist(Sample.ViewLocal.GetLocation(), Other.ViewLocal.GetLocation())));
				Test.TestEqual(TEXT("Same spring arm length in centimetres"), Sample.ArmCm, Other.ArmCm);
				Test.TestTrue(TEXT("Same socket offset"), Sample.SocketCm.Equals(Other.SocketCm, 0.01));
				Test.TestTrue(TEXT("Same camera component pose relative to the ship"),
					Sample.ComponentLocal.GetLocation().Equals(Other.ComponentLocal.GetLocation(), 2.0) &&
					Sample.ComponentLocal.GetRotation().AngularDistance(Other.ComponentLocal.GetRotation()) < 0.001);
				Test.TestTrue(TEXT("Same player camera pose relative to the ship"),
					Sample.ViewLocal.GetLocation().Equals(Other.ViewLocal.GetLocation(), 5.0) &&
					Sample.ViewLocal.GetRotation().AngularDistance(Other.ViewLocal.GetRotation()) < 0.002);
			}
			++Step;
			if (Step == 6)
			{
				if (OpenCameraTestMap(*PC))
				{
					PC->SwitchToVesselFromMap(Original.Get());
				}
				Swarm->ClearStressRecords();
				Normal->Destroy();
				return true;
			}
			return false;
		}
	private:
		FAutomationTestBase& Test;
		const double Deadline = FPlatformTime::Seconds() + 60.0;
		int32 Step = 0;
		bool bTravelRequested = false;
		TWeakObjectPtr<UWorld> PreviousWorld;
		TWeakObjectPtr<AVessel> Original, Normal;
		UVesselDefinition* Definition = nullptr;
		FCosmBodyHandle Body;
		FOrbitalElements Elements;
		FCosmVesselRuntimeState State;
		FVector ReferenceVelocityMps = FVector::ZeroVector;
		FName Id;
		FVesselCameraSample Reference[3];
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmSwarmCameraTest, "CosmFoundry.Baseline.SwarmCameraParity",
	EAutomationTestFlags::ClientContext | EAutomationTestFlags::EngineFilter)

bool FCosmSwarmCameraTest::RunTest(const FString& Parameters)
{
	AddCommand(new FCompareSwarmCamera(*this));
	return true;
}
#endif
