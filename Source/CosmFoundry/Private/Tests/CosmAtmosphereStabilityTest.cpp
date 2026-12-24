// Regression test for the periodic lighting/exposure flicker: while a craft
// moves through space (atmosphere blend clamped to 1), the controller's
// altitude updater must not keep rewriting the sky atmosphere, sky light
// intensity or post-process settings on its 1 Hz / 800 m cadence.
#include "CosmGameplayScenario.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetSceneSubsystem.h"
#include "CosmTimeSubsystem.h"
#include "CosmosLightingRig.h"
#include "Engine/PostProcessVolume.h"
#include "EngineUtils.h"

using namespace CosmGameplayTest;

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FCosmAtmosphereStabilityTest, "CosmFoundry.Flight.LightingNoPeriodicReset", GameplayFlags)

bool FCosmAtmosphereStabilityTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	auto* Scenario = new FGameplayScenario(*this);

	struct FState
	{
		TWeakObjectPtr<ACosmosLightingRig> Rig;
		TWeakObjectPtr<USkyAtmosphereComponent> Atmosphere;
		TWeakObjectPtr<APostProcessVolume> PostProcess;
		int32 SkySetCountAtStart = 0;
		float ExposureBiasAtStart = 0.0f;
		float SentinelMultiScattering = -1.0f;
		double StartWorldSec = 0.0;
	};
	const TSharedRef<FState> State = MakeShared<FState>();

	Scenario->AddStep(TEXT("moving the vessel into a high orbit above the atmosphere"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		AVessel* Ship = Cast<AVessel>(PC.GetPawn());
		UCosmOrbitSubsystem* Orbit = World.GetSubsystem<UCosmOrbitSubsystem>();
		UCosmOriginSubsystem* Origin = World.GetSubsystem<UCosmOriginSubsystem>();
		UCosmTimeSubsystem* Time = World.GetSubsystem<UCosmTimeSubsystem>();
		FCosmBodyInfo Home;
		if (!TestTrue(TEXT("vessel, orbit, origin, time and home body"), Ship && Orbit && Origin && Time && GetHomeBody(*this, World, Home)))
		{
			return true;
		}
		for (TActorIterator<ACosmosLightingRig> It(&World); It; ++It)
		{
			State->Rig = *It;
			break;
		}
		for (TActorIterator<APostProcessVolume> It(&World); It; ++It)
		{
			if (It->ActorHasTag(TEXT("CosmOwned")) && It->bUnbound)
			{
				State->PostProcess = *It;
				break;
			}
		}
		if (!TestTrue(TEXT("lighting rig and post process volume exist"), State->Rig.IsValid() && State->PostProcess.IsValid()))
		{
			return true;
		}
		State->Atmosphere = State->Rig->GetAtmosphere();
		if (!TestTrue(TEXT("lighting rig has a sky atmosphere"), State->Atmosphere.IsValid()))
		{
			return true;
		}
		const double Epoch = Time->GetUniverseTime();
		FCosmBodyInfo Info;
		if (!TestTrue(TEXT("home body info"), Orbit->GetBodyInfoAtTime(Home.Handle, Epoch, Info)))
		{
			return true;
		}
		// 300 km above the datum: well outside the 100 km atmosphere.
		const double RadiusM = Info.SurfaceRadiusM + 300000.0;
		const FVector Up = FVector::UpVector;
		const FVector Tangent = FVector::RightVector;
		const double SpeedMps = FMath::Sqrt(Info.GM / RadiusM);
		const bool bOnRails = Ship->ForceRailsState(Info.UniPosM + Up * RadiusM, Info.UniVelMps + Tangent * SpeedMps);
		TestTrue(TEXT("Vessel placed in orbit"), bOnRails);
		Origin->SetFocusActor(Ship);
		TestTrue(TEXT("Origin re-anchors to the orbiting vessel"),
			Origin->RebaseWorldToUniverseOrigin(Ship->GetUniversePosMeters()));
		// Let the first altitude update write the space regime and settle.
		State->StartWorldSec = World.GetTimeSeconds() + 2.5;
		return true;
	}, 20.0);

	Scenario->AddStep(TEXT("planting an atmosphere sentinel after the space regime settles"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		if (World.GetTimeSeconds() < State->StartWorldSec)
		{
			return false;
		}
		ACosmosLightingRig* Rig = State->Rig.Get();
		USkyAtmosphereComponent* Atmosphere = State->Atmosphere.Get();
		APostProcessVolume* PostProcess = State->PostProcess.Get();
		if (!TestTrue(TEXT("rig, atmosphere and post process survive"), Rig && Atmosphere && PostProcess))
		{
			return true;
		}
		State->SkySetCountAtStart = Rig->GetSkyIntensitySetCount();
		State->ExposureBiasAtStart = PostProcess->Settings.AutoExposureBias;
		State->SentinelMultiScattering = 0.421f;
		Atmosphere->SetMultiScatteringFactor(State->SentinelMultiScattering);
		TestTrue(TEXT("Space exposure bias uses the high-altitude target"),
			FMath::IsNearlyEqual(State->ExposureBiasAtStart, -0.95f, 0.05f));
		State->StartWorldSec = World.GetTimeSeconds();
		AddInfo(FString::Printf(TEXT("AtmoStability: start skySetCount=%d bias=%.3f sentinel=%.3f"),
			State->SkySetCountAtStart, State->ExposureBiasAtStart, State->SentinelMultiScattering));
		return true;
	}, 20.0);

	Scenario->AddStep(TEXT("checking three seconds of orbit altitude updates do not rewrite lighting"), [this, State](ACosmPlayerController& PC)
	{
		UWorld& World = *PC.GetWorld();
		// Run at least three 1 Hz altitude-update attempts while orbiting.
		if (World.GetTimeSeconds() - State->StartWorldSec < 3.2)
		{
			return false;
		}
		ACosmosLightingRig* Rig = State->Rig.Get();
		USkyAtmosphereComponent* Atmosphere = State->Atmosphere.Get();
		APostProcessVolume* PostProcess = State->PostProcess.Get();
		if (!TestTrue(TEXT("rig, atmosphere and post process still valid"), Rig && Atmosphere && PostProcess))
		{
			return true;
		}
		const int32 SkySetDelta = Rig->GetSkyIntensitySetCount() - State->SkySetCountAtStart;
		const float MultiScattering = Atmosphere->MultiScatteringFactor;
		const float Bias = PostProcess->Settings.AutoExposureBias;
		AddInfo(FString::Printf(TEXT("AtmoStability: after 3s skySetDelta=%d multiScattering=%.3f bias=%.3f"),
			SkySetDelta, MultiScattering, Bias));
		TestEqual(TEXT("No redundant SkyLight intensity writes while orbiting in space"), SkySetDelta, 0);
		TestTrue(TEXT("Atmosphere parameters are not rewritten when the blend regime is unchanged"),
			FMath::IsNearlyEqual(MultiScattering, State->SentinelMultiScattering, 1.0e-4f));
		TestTrue(TEXT("Space exposure bias stays on its settled target"),
			FMath::IsNearlyEqual(Bias, State->ExposureBiasAtStart, 1.0e-4f));
		return true;
	}, 30.0);

	AddCommand(Scenario);
	return true;
}

#endif
