#include "CosmosLightingSubsystem.h"

#include "CosmLighting.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmosLightingRig.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/PostProcessVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"

bool UCosmosLightingSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

TStatId UCosmosLightingSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UCosmosLightingSubsystem, STATGROUP_Tickables);
}

void UCosmosLightingSubsystem::SetAtmosphereLook(const FCosmAtmosphereLook& InLook)
{
	CurrentLook = InLook;
	bHasLook = true;
}

void UCosmosLightingSubsystem::SetVabOverride(
	bool bActive, float InExposureBias, float InSkyIntensityScale)
{
	bVabOverrideActive = bActive;
	VabExposureBias = InExposureBias;
	VabSkyIntensityScale = FMath::Clamp(InSkyIntensityScale, 0.0f, 4.0f);
}

void UCosmosLightingSubsystem::ApplyPostProcess(const FCosmAtmosphereLook& Look)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!PostProcess.IsValid())
	{
		for (TActorIterator<APostProcessVolume> It(World); It; ++It)
		{
			if (It->ActorHasTag(TEXT("CosmOwned")) && It->bUnbound)
			{
				PostProcess = *It;
				break;
			}
		}
	}
	APostProcessVolume* Volume = PostProcess.Get();
	if (!Volume)
	{
		return;
	}
	const float TargetBias = bVabOverrideActive ? VabExposureBias : Look.ExposureBias;
	const float TargetBloom = Look.BloomIntensity;
	const float TargetSat = Look.ColorSaturation;
	FPostProcessSettings& S = Volume->Settings;
	// Only write when the target actually differs: assigning the same
	// FPostProcessSettings retriggers the post-process history and produced a
	// visible periodic brightness dip while orbiting.
	const bool bNeedsWrite = !S.bOverride_AutoExposureBias
		|| !FMath::IsNearlyEqual(S.AutoExposureBias, TargetBias, 0.002f)
		|| !S.bOverride_BloomIntensity
		|| !FMath::IsNearlyEqual(S.BloomIntensity, TargetBloom, 0.004f)
		|| !S.bOverride_ColorSaturation
		|| !FMath::IsNearlyEqual(static_cast<float>(S.ColorSaturation.X), TargetSat, 0.002f);
	if (!bNeedsWrite)
	{
		return;
	}
	S.bOverride_AutoExposureBias = true;
	S.AutoExposureBias = TargetBias;
	S.bOverride_BloomIntensity = true;
	S.BloomIntensity = TargetBloom;
	S.bOverride_ColorSaturation = true;
	S.ColorSaturation = FVector4(TargetSat, TargetSat, TargetSat, 1.0f);
}

void UCosmosLightingSubsystem::Tick(float DeltaTime)
{
	if (!bEnabled)
	{
		return;
	}
	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World ? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	APlayerController* Controller = World ? World->GetFirstPlayerController() : nullptr;
	if (!Origin || !Orbit || !Controller || !Controller->PlayerCameraManager)
	{
		return;
	}

	const FVector CameraUniM = Origin->ToUniverseM(Controller->PlayerCameraManager->GetCameraLocation());
	const FCosmBodyHandle BodyHandle = Orbit->FindSOIBody(CameraUniM);
	FCosmBodyInfo BodyInfo;
	FCosmBodyInfo StarInfo;
	if (!Orbit->GetBodyInfo(BodyHandle, BodyInfo) || BodyInfo.GM <= 0.0
		|| !Orbit->GetBodyInfo(Orbit->GetRootBodyHandle(), StarInfo))
	{
		return;
	}

	if (!Rig.IsValid())
	{
		for (TActorIterator<ACosmosLightingRig> It(World); It; ++It)
		{
			Rig = *It;
			break;
		}
	}
	ACosmosLightingRig* LightingRig = Rig.Get();
	if (!LightingRig)
	{
		return;
	}

	// Every rendered frame: the atmosphere must follow the ephemeris and any
	// origin rebase, not the slower lighting refresh.
	LightingRig->SetActorLocation(Origin->ToWorldCm(BodyInfo.UniPosM));
	const bool bChangedBody = LastBodyHandle != BodyHandle.Handle;
	if (bChangedBody)
	{
		LastBodyHandle = BodyHandle.Handle;
		if (BodyInfo.AtmosphereTopM > 0.0 && BodyInfo.SurfaceRadiusM > 0.0)
		{
			LightingRig->ConfigurePlanetAtmosphere(
				BodyInfo.SurfaceRadiusM / 1000.0,
				(BodyInfo.SurfaceRadiusM + BodyInfo.AtmosphereTopM) / 1000.0);
		}
		else
		{
			LightingRig->SetAtmosphereEnabled(false);
		}
	}

	AccumSec += DeltaTime;
	const bool bFullUpdate = bChangedBody || AccumSec >= 0.1f;

	FCosmLightingInput Input;
	Input.ShipUniM = CameraUniM;
	Input.StarUniM = StarInfo.UniPosM;
	Input.BodyUniM = BodyInfo.UniPosM;
	Input.BodyRadiusM = BodyInfo.SurfaceRadiusM;
	Input.AtmosphereTopM = BodyInfo.AtmosphereTopM;
	// Same occluder set as the electrical bus: every body except the star.
	TArray<FCosmBodyInfo> Bodies;
	Orbit->GetAllBodies(Bodies);
	for (const FCosmBodyInfo& OccluderBody : Bodies)
	{
		if (OccluderBody.Handle != StarInfo.Handle && OccluderBody.SurfaceRadiusM > 0.0)
		{
			CosmSun::FCosmSunOccluder& Occluder = Input.Occluders.AddDefaulted_GetRef();
			Occluder.CentreUniM = OccluderBody.UniPosM;
			Occluder.RadiusM = OccluderBody.SurfaceRadiusM;
		}
	}
	const FCosmLightingState State = CosmLighting::BuildState(Input);

	if (!bFullUpdate)
	{
		// Every rendered frame: keep the directional sun/fill and sky-light
		// modulation aligned with the ephemeris. During high time warp the sun
		// direction can change fast enough that the 10 Hz look cadence left the
		// star sphere, atmospheric sun disk and lit terrain visibly separated.
		// The heavy atmosphere scattering / exposure look stays at 10 Hz below.
		LightingRig->Apply(State);
		return;
	}
	AccumSec = 0.0f;

	if (!bHasLook)
	{
		CurrentLook = CosmLighting::BuildAtmosphereLook(FCosmAtmosphereLookInput());
		bHasLook = true;
	}
	FCosmAtmosphereLook EffectiveLook = CurrentLook;
	if (BodyInfo.AtmosphereTopM <= 0.0)
	{
		// Outside an atmosphere body the look is airless regardless of the
		// last submitted surface regime.
		EffectiveLook = CosmLighting::BuildAtmosphereLook(FCosmAtmosphereLookInput());
	}
	if (bVabOverrideActive)
	{
		EffectiveLook.SkyLightBaseIntensity *= VabSkyIntensityScale;
	}
	LightingRig->ApplyEnvironment(State, EffectiveLook);
	ApplyPostProcess(EffectiveLook);
}