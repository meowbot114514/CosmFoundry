#include "CosmosLightingSubsystem.h"

#include "CosmLighting.h"
#include "CosmOrbitSubsystem.h"
#include "CosmOriginSubsystem.h"
#include "CosmosLightingRig.h"
#include "Camera/PlayerCameraManager.h"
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
	if (!bChangedBody && AccumSec < 0.1f)
	{
		return;
	}
	AccumSec = 0.0f;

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


	LightingRig->Apply(State);
}