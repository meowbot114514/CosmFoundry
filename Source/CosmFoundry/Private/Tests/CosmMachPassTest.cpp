#include "CosmGameplayScenario.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "CosmCameraRigComponent.h"
#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif
#include "CosmVesselAssembler.h"
#include "ProceduralMeshComponent.h"
#include "UnrealClient.h"
#include "HAL/IConsoleManager.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCosmMachPassTest, "CosmFoundry.Rendered.MachPass",
	CosmGameplayTest::GameplayFlags | EAutomationTestFlags::NonNullRHI)

bool FCosmMachPassTest::RunTest(const FString&)
{
	struct FState
	{
		int32 Frames = 0;
		IConsoleVariable* Debug = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.DrawAero"));
		int32 Previous = Debug ? Debug->GetInt() : 0;
	};
	auto State = MakeShared<FState>();
	auto* Scenario = new CosmGameplayTest::FGameplayScenario(*this, false);
	Scenario->SetCleanup([State] { if (State->Debug) { State->Debug->Set(State->Previous, ECVF_SetByConsole); } });
	Scenario->AddStep(TEXT("start the catalog aircraft"), [this, State](ACosmPlayerController& PC)
	{
		if (!Cast<AVessel>(PC.GetPawn())) { PC.CosmPossessVessel(); }
		if (!TestTrue(TEXT("Start daylight Mach demo"), PC.StartMachTest())) { return true; }
		CastChecked<AVessel>(PC.GetPawn())->AddCameraZoom(-3.f);
		State->Frames = 0;
		return true;
	});
	for (int32 Pass = 0; Pass < 5; ++Pass)
	{
		Scenario->AddStep(TEXT("fly through the Mach envelope"), [this, State, Pass](ACosmPlayerController& PC)
		{
			auto* Ship = Cast<AVessel>(PC.GetPawn());
			if (!TestNotNull(TEXT("Controlled craft"), Ship)) { return true; }
			const float Targets[] = {1.01f, 1.7f, 1.2f, .55f, .72f};
			const int32 Frame = State->Frames++;
			if (Frame == 4)
			{
				if (!State->Debug)
				{
					State->Debug = IConsoleManager::Get().FindConsoleVariable(TEXT("cosm.Vessel.DrawAero"));
					if (!TestNotNull(TEXT("Load overlay switch"), State->Debug)) { return true; }
					State->Previous = State->Debug->GetInt();
				}
				if (Pass == 4)
				{
					Ship->ApplyCraftDefinition(CosmVesselAssembler::CreateDemoRocket(Ship));
					Ship->AddCameraZoom(-1.f);
				}
				State->Debug->Set(Pass == 2 || Pass == 4 ? 4 : 0, ECVF_SetByConsole);
				PC.CosmMachPass(Targets[Pass], 2.f);
			}
			if (Pass == 0 && Frame == 12)
			{
				if (auto* Rig = PC.FindComponentByClass<UCosmCameraRigComponent>()) { Rig->AddLookDelta(61., 6.); }
#if WITH_EDITOR
				FAssetCompilingManager::Get().FinishAllCompilation();
#endif
			}
			if (Frame < 54) { return false; }
			if (Frame == 54)
			{
				auto Components = Ship->GetComponentsByTag(UProceduralMeshComponent::StaticClass(), TEXT("CosmFlightVapor"));
				if (!TestEqual(TEXT("One reusable vapor mesh"), Components.Num(), 1)) { return true; }
				auto* Mesh = CastChecked<UProceduralMeshComponent>(Components[0]);
				TestTrue(TEXT("Transonic/supersonic only"), Mesh->IsVisible() == (Pass < 3));
				TestTrue(TEXT("No vapor collision"), Mesh->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
				TestTrue(TEXT("Valid mesh and material"), Mesh->GetProcMeshSection(0) && Mesh->GetMaterial(0));
				if (Pass < 3 && Mesh->GetProcMeshSection(0))
				{
					int32 MaxAlpha = 0;
					for (const auto& V : Mesh->GetProcMeshSection(0)->ProcVertexBuffer) { MaxAlpha = FMath::Max(MaxAlpha, int32(V.Color.A)); }
					AddInfo(FString::Printf(TEXT("Vapor alpha %d extent %s render %d offset %.1f"), MaxAlpha,
						*Mesh->Bounds.BoxExtent.ToString(), int32(Mesh->WasRecentlyRendered()), FVector::Dist(Mesh->GetComponentLocation(), Ship->GetActorLocation())));
					TestTrue(TEXT("Vapor mask populated"), MaxAlpha > 0);
				}
				TestTrue(TEXT("Air-relative speed"), FMath::Abs(Ship->LastAero.Mach - Targets[Pass]) < .14);
				if (Pass < 4) { TestTrue(TEXT("Aircraft forces available"), !Ship->LastAero.AircraftLoads.IsEmpty()); }
				else
				{
					const auto& Mass = Ship->GetPartMassStates();
					TestTrue(TEXT("Multi-part rocket"), Mass.Num() > 1);
					TestEqual(TEXT("Application points"), Ship->GetLastAeroPointsLocalM().Num(), Mass.Num());
					for (int32 I = 0; I < Mass.Num() && Ship->AeroParts.IsValidIndex(I); ++I)
					{
						TestEqual(TEXT("Force and mass correspond"), Ship->AeroParts[I].DefinitionIndex, Mass[I].DefinitionIndex);
					}
				}
				TestEqual(TEXT("Part mass and force rows"), Ship->GetPartMassStates().Num(), Ship->GetLastAeroForcesLocalN().Num());
				AddInfo(FString::Printf(TEXT("Pass %d Mach %.3f q %.0f Pa"), Pass, Ship->LastAero.Mach, Ship->LastAero.DynamicPressurePa));
				FScreenshotRequest::RequestScreenshot(FString::Printf(TEXT("MachPass%d"), Pass), false, false);
			}
			if (Frame < 59 || FScreenshotRequest::IsScreenshotRequested()) { return false; }
			State->Frames = 0;
			return true;
		});
	}
	AddCommand(Scenario);
	return true;
}
#endif
