#include "CosmosLightingRig.h"

#include "Components/DirectionalLightComponent.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Components/SceneComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/SkyLightComponent.h"

ACosmosLightingRig::ACosmosLightingRig()
{
	PrimaryActorTick.bCanEverTick = false;

	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	SetRootComponent(Root);

	SunLight = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("SunLight"));
	SunLight->SetupAttachment(Root);
	SunLight->SetMobility(EComponentMobility::Movable);
	SunLight->SetAtmosphereSunLight(true);
	SunLight->SetAtmosphereSunLightIndex(0);
	// The star is the authoritative key light; the night fill is deferred-only
	// so the renderer does not warn about two forward-shading directionals.
	SunLight->SetForwardShadingPriority(1);

	FillLight = CreateDefaultSubobject<UDirectionalLightComponent>(TEXT("FillLight"));
	FillLight->SetupAttachment(Root);
	FillLight->SetMobility(EComponentMobility::Movable);
	FillLight->SetCastShadows(false);
	FillLight->SetAtmosphereSunLight(false);
	FillLight->SetForwardShadingPriority(0);
	FillLight->SetLightColor(FLinearColor(0.55f, 0.68f, 1.0f));
	FillLight->SetIntensity(BaseFillIntensity);

	SkyLight = CreateDefaultSubobject<USkyLightComponent>(TEXT("SkyLight"));
	SkyLight->SetupAttachment(Root);
	SkyLight->SetMobility(EComponentMobility::Movable);
	SkyLight->bRealTimeCapture = true;
	SkyLight->SetIntensity(BaseSkyIntensity);

	Atmosphere = CreateDefaultSubobject<USkyAtmosphereComponent>(TEXT("Atmosphere"));
	Atmosphere->SetupAttachment(Root);
	Atmosphere->SetMobility(EComponentMobility::Movable);
	Atmosphere->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
	Atmosphere->SetVisibility(false);

	Fog = CreateDefaultSubobject<UExponentialHeightFogComponent>(TEXT("Fog"));
	Fog->SetupAttachment(Root);
	Fog->SetMobility(EComponentMobility::Movable);
	Fog->SetVisibility(false);
	Fog->SetFogDensity(0.02f);
}

void ACosmosLightingRig::InitializeRig(const FVector& LightDirectionUni, const FLinearColor& InSunColor, float InSunIntensity)
{
	BaseSunIntensity = FMath::Max(InSunIntensity, 0.0f);
	if (SunLight)
	{
		SunLight->SetLightColor(InSunColor);
		SunLight->SetIntensity(BaseSunIntensity);
		SunLight->SetWorldRotation(FRotationMatrix::MakeFromX(LightDirectionUni.GetSafeNormal()).Rotator());
	}
	if (FillLight)
	{
		FillLight->SetWorldRotation(FRotationMatrix::MakeFromX(-LightDirectionUni.GetSafeNormal()).Rotator());
	}
}

void ACosmosLightingRig::ConfigurePlanetAtmosphere(double BottomRadiusKm, double TopRadiusKm)
{
	if (Atmosphere)
	{
		Atmosphere->SetVisibility(true);
		Atmosphere->SetBottomRadius(static_cast<float>(FMath::Max(BottomRadiusKm, 1.0)));
		Atmosphere->SetAtmosphereHeight(static_cast<float>(
			FMath::Max(TopRadiusKm - BottomRadiusKm, 10.0)));
		Atmosphere->SetGroundAlbedo(FColor(45, 65, 85));
	}
}

void ACosmosLightingRig::SetSkyIntensity(float InIntensity)
{
	BaseSkyIntensity = FMath::Max(InIntensity, 0.0f);
	if (SkyLight)
	{
		SkyLight->SetIntensity(BaseSkyIntensity);
	}
}

void ACosmosLightingRig::SetAtmosphereEnabled(bool bEnabled)
{
	if (Atmosphere)
	{
		Atmosphere->SetVisibility(bEnabled);
	}
	if (Fog && !bEnabled)
	{
		Fog->SetVisibility(false);
	}
}

void ACosmosLightingRig::Apply(const FCosmLightingState& State)
{
	const FVector LightDirection = -State.SunDirectionUni.GetSafeNormal();
	if (SunLight)
	{
		SunLight->SetWorldRotation(FRotationMatrix::MakeFromX(LightDirection).Rotator());
		const float EclipseScale = FMath::Clamp(1.0 - State.EclipseFraction, 0.0, 1.0);
		const float NightScale = FMath::Lerp(1.0f, 0.12f, FMath::Clamp(State.NightFactor, 0.0, 1.0));
		SunLight->SetIntensity(BaseSunIntensity * EclipseScale * NightScale);
	}
	if (FillLight)
	{
		FillLight->SetWorldRotation(FRotationMatrix::MakeFromX(-LightDirection).Rotator());
		// The fill reads as ambient night; keep it steady so the dark side is
		// readable instead of flickering with the day cycle.
		FillLight->SetIntensity(BaseFillIntensity);
	}
	if (SkyLight)
	{
		// Real-time capture follows the sky; only the scale changes with the
		// day/night cycle and an eclipse.
		const float NightScale = FMath::Lerp(1.0f, 0.25f, FMath::Clamp(State.NightFactor, 0.0, 1.0));
		const float EclipseScale = FMath::Clamp(1.0 - 0.7 * State.EclipseFraction, 0.0, 1.0);
		SkyLight->SetIntensity(BaseSkyIntensity * NightScale * EclipseScale);
	}
	if (Fog)
	{
		// Fog is a surface/atmosphere effect; it stays out of the vacuum view.
		Fog->SetVisibility(State.bInAtmosphere);
	}
}
bool ACosmosLightingRig::IsAtmosphereVisible() const
{
	return Atmosphere && Atmosphere->IsVisible();
}