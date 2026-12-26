#include "CosmosLightingRig.h"

#include "Components/DirectionalLightComponent.h"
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
	// Global atmosphere transmittance is evaluated for a camera at the world +Z
	// pole, but this rig lights planets at arbitrary directions. Evaluate the
	// sun transmittance per pixel so lit terrain stays white at local noon
	// instead of inheriting a horizon-red tint from the pole assumption.
	SunLight->bPerPixelAtmosphereTransmittance = true;
	// Enlarged artistic sun disk shared with the star visual sphere; the
	// SkyAtmosphere forward-scattering halo around the disk carries the glow.
	SunLight->SetLightSourceAngle(static_cast<float>(CosmLighting::SunVisualDiameterDeg));
	SunLight->SetAtmosphereSunDiskColorScale(FLinearColor(
		CosmLighting::SunDiskBrightnessScale, CosmLighting::SunDiskBrightnessScale,
		CosmLighting::SunDiskBrightnessScale, 1.0f));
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
	SkyLight->SetIntensity(BaseSkyIntensity * SkyModulation);

	Atmosphere = CreateDefaultSubobject<USkyAtmosphereComponent>(TEXT("Atmosphere"));
	Atmosphere->SetupAttachment(Root);
	Atmosphere->SetMobility(EComponentMobility::Movable);
	Atmosphere->TransformMode = ESkyAtmosphereTransformMode::PlanetCenterAtComponentTransform;
	Atmosphere->SetVisibility(false);

	// A world-Z fog plane through the planet centre submerges one hemisphere.
	// SkyAtmosphere supplies radial aerial perspective everywhere on the globe.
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
		const float Effective = BaseSkyIntensity * SkyModulation;
		if (!FMath::IsNearlyEqual(SkyLight->Intensity, Effective, 1.0e-5f))
		{
			SkyLight->SetIntensity(Effective);
			++SkyIntensitySetCount;
		}
	}
}

void ACosmosLightingRig::SetAtmosphereEnabled(bool bEnabled)
{
	if (Atmosphere)
	{
		Atmosphere->SetVisibility(bEnabled);
	}

}

void ACosmosLightingRig::Apply(const FCosmLightingState& State)
{
	const FVector LightDirection = -State.SunDirectionUni.GetSafeNormal();
	if (SunLight)
	{
		SunLight->SetWorldRotation(FRotationMatrix::MakeFromX(LightDirection).Rotator());
		const float EclipseScale = FMath::Clamp(1.0f - static_cast<float>(State.EclipseFraction), 0.0f, 1.0f);
		const float NightScale = FMath::Lerp(1.0f, 0.12f, FMath::Clamp(static_cast<float>(State.NightFactor), 0.0f, 1.0f));
		const float Effective = BaseSunIntensity * EclipseScale * NightScale;
		if (!FMath::IsNearlyEqual(SunLight->Intensity, Effective, 1.0e-4f))
		{
			SunLight->SetIntensity(Effective);
		}
	}
	if (FillLight)
	{
		FillLight->SetWorldRotation(FRotationMatrix::MakeFromX(-LightDirection).Rotator());
		// The fill reads as ambient night; keep it steady so the dark side is
		// readable instead of flickering with the day cycle.
	}
	if (SkyLight)
	{
		// Real-time capture follows the sky; only the scale changes with the
		// day/night cycle and an eclipse.
		const float NightScale = FMath::Lerp(1.0f, 0.25f, FMath::Clamp(static_cast<float>(State.NightFactor), 0.0f, 1.0f));
		const float EclipseScale = FMath::Clamp(1.0f - 0.7f * static_cast<float>(State.EclipseFraction), 0.0f, 1.0f);
		// Altitude updates arrive independently of the lighting clock.
		SkyModulation = NightScale * EclipseScale;
		const float Effective = BaseSkyIntensity * SkyModulation;
		if (!FMath::IsNearlyEqual(SkyLight->Intensity, Effective, 1.0e-5f))
		{
			SkyLight->SetIntensity(Effective);
			++SkyIntensitySetCount;
		}
	}
}
bool ACosmosLightingRig::IsAtmosphereVisible() const
{
	return Atmosphere && Atmosphere->IsVisible();
}

void ACosmosLightingRig::ApplyAtmosphereLook(const FCosmAtmosphereLook& Look)
{
	if (!Atmosphere || !Look.bHasAtmosphere)
	{
		return;
	}
	Atmosphere->SetRayleighScatteringScale(static_cast<float>(Look.RayleighScatteringScale));
	Atmosphere->SetRayleighScattering(Look.Rayleigh);
	Atmosphere->SetRayleighExponentialDistribution(static_cast<float>(Look.RayleighExponentialDistribution));
	Atmosphere->SetMieScatteringScale(static_cast<float>(Look.MieScatteringScale));
	Atmosphere->SetMieScattering(Look.Mie);
	Atmosphere->SetMieAbsorptionScale(static_cast<float>(Look.MieAbsorptionScale));
	Atmosphere->SetMieAbsorption(Look.Mie * 0.22f);
	Atmosphere->SetMieAnisotropy(static_cast<float>(Look.MieAnisotropy));
	Atmosphere->SetMieExponentialDistribution(static_cast<float>(Look.MieExponentialDistribution));
	Atmosphere->SetMultiScatteringFactor(static_cast<float>(Look.MultiScatteringFactor));
	Atmosphere->SetOtherAbsorptionScale(static_cast<float>(Look.OtherAbsorptionScale));
	Atmosphere->SetGroundAlbedo(Look.GroundAlbedo.ToFColor(false));
	Atmosphere->SetSkyLuminanceFactor(Look.SkyLuminanceFactor);
}

void ACosmosLightingRig::ApplyEnvironment(
	const FCosmLightingState& State, const FCosmAtmosphereLook& Look)
{
	BaseSkyIntensity = FMath::Max(Look.SkyLightBaseIntensity, 0.0f);
	if (Look.bHasAtmosphere)
	{
		if (!bHasAppliedLook || !AppliedLook.AtmosphereEquals(Look))
		{
			ApplyAtmosphereLook(Look);
			AppliedLook = Look;
			bHasAppliedLook = true;
			++AtmosphereApplyCount;
		}
		else
		{
			// Keep non-atmosphere fields current without rewriting the sky.
			AppliedLook = Look;
		}
	}
	else
	{
		// Airless bodies keep the shared scattering buffer untouched; the
		// next atmosphere body recomputes it because the look differs.
		AppliedLook = Look;
		bHasAppliedLook = true;
	}
	Apply(State);
}