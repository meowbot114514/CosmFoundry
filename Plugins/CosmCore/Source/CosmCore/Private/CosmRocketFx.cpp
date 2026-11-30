#include "CosmRocketFx.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Actor.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"

namespace
{
	UStaticMesh* LoadConeMesh()
	{
		static TWeakObjectPtr<UStaticMesh> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UStaticMesh>(
				nullptr, TEXT("/Engine/BasicShapes/Cone.Cone"));
		}
		return Cached.Get();
	}

	UMaterialInterface* LoadBaseMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Cached;
		if (!Cached.IsValid())
		{
			Cached = LoadObject<UMaterialInterface>(
				nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
		}
		return Cached.Get();
	}

	UStaticMeshComponent* CreateCone(
		AActor* Owner,
		USceneComponent* Attach,
		const FVector& Offset,
		const FVector& Scale,
		UMaterialInstanceDynamic*& OutMaterial)
	{
		if (!Owner || !Attach)
		{
			return nullptr;
		}
		UStaticMesh* Mesh = LoadConeMesh();
		if (!Mesh)
		{
			return nullptr;
		}

		UStaticMeshComponent* Component = NewObject<UStaticMeshComponent>(Owner);
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetGenerateOverlapEvents(false);
		Component->SetCastShadow(false);
		Component->SetStaticMesh(Mesh);
		Component->RegisterComponent();
		Component->AttachToComponent(
			Attach, FAttachmentTransformRules::KeepRelativeTransform);
		Component->SetRelativeLocation(Offset);
		Component->SetRelativeScale3D(Scale);
		Component->SetVisibility(false, true);

		if (UMaterialInterface* Base = LoadBaseMaterial())
		{
			OutMaterial = UMaterialInstanceDynamic::Create(Base, Component);
			if (OutMaterial)
			{
				OutMaterial->SetVectorParameterValue(
					TEXT("Color"), FLinearColor(1.0f, 0.42f, 0.05f, 1.0f));
				Component->SetMaterial(0, OutMaterial);
			}
		}
		return Component;
	}
}

void CosmRocketFx::CreatePlume(
	AActor* Owner,
	USceneComponent* Attach,
	FEnginePlume& OutPlume,
	const FVector& RelativeOffsetCm)
{
	if (OutPlume.OuterMesh)
	{
		return;
	}

	OutPlume.OuterMesh = CreateCone(
		Owner, Attach, RelativeOffsetCm,
		FVector(2.8, 2.8, 7.0), OutPlume.OuterMaterial);
	OutPlume.InnerMesh = CreateCone(
		Owner, Attach, RelativeOffsetCm + FVector(0.0, 0.0, 100.0),
		FVector(1.6, 1.6, 4.4), OutPlume.InnerMaterial);
	if (OutPlume.InnerMaterial)
	{
		OutPlume.InnerMaterial->SetVectorParameterValue(
			TEXT("Color"), FLinearColor(1.0f, 0.88f, 0.35f, 1.0f));
	}

	OutPlume.Light = NewObject<UPointLightComponent>(Owner);
	if (OutPlume.Light)
	{
		OutPlume.Light->SetMobility(EComponentMobility::Movable);
		OutPlume.Light->SetupAttachment(Attach);
		OutPlume.Light->SetRelativeLocation(RelativeOffsetCm + FVector(0.0, 0.0, 250.0));
		OutPlume.Light->SetLightColor(FLinearColor(1.0f, 0.46f, 0.10f));
		OutPlume.Light->SetAttenuationRadius(3500.0f);
		OutPlume.Light->SetIntensity(0.0f);
		OutPlume.Light->SetCastShadows(false);
		OutPlume.Light->RegisterComponent();
	}
}

void CosmRocketFx::UpdatePlume(
	FEnginePlume& Plume,
	double Throttle,
	double TimeSeconds,
	double LengthScale)
{
	const double SafeThrottle = FMath::Clamp(Throttle, 0.0, 1.0);
	const bool bActive = SafeThrottle > 0.005;
	const float Flicker = 0.88f + 0.12f * FMath::Sin(
		static_cast<float>(TimeSeconds) * 41.0f + Plume.Phase);
	const float FineFlicker = 0.94f + 0.06f * FMath::Sin(
		static_cast<float>(TimeSeconds) * 67.0f + Plume.Phase * 1.7f);
	const float Length = static_cast<float>(LengthScale)
		* (0.35f + 0.65f * static_cast<float>(SafeThrottle));

	if (Plume.OuterMesh)
	{
		Plume.OuterMesh->SetVisibility(bActive, true);
		Plume.OuterMesh->SetRelativeScale3D(FVector(
			(1.7f + 0.9f * static_cast<float>(SafeThrottle)) * FineFlicker,
			(1.7f + 0.9f * static_cast<float>(SafeThrottle)) * FineFlicker,
			4.0f * Length * Flicker));
	}
	if (Plume.InnerMesh)
	{
		Plume.InnerMesh->SetVisibility(bActive, true);
		Plume.InnerMesh->SetRelativeScale3D(FVector(
			(0.9f + 0.5f * static_cast<float>(SafeThrottle)) * FineFlicker,
			(0.9f + 0.5f * static_cast<float>(SafeThrottle)) * FineFlicker,
			2.2f * Length * Flicker));
	}
	if (Plume.Light)
	{
		Plume.Light->SetIntensity(bActive
			? (2500.0f + 12000.0f * static_cast<float>(SafeThrottle)) * Flicker
			: 0.0f);
	}
}

void CosmRocketFx::FlashPlume(FEnginePlume& Plume, double Intensity)
{
	if (Plume.Light)
	{
		Plume.Light->SetIntensity(
			FMath::Max(static_cast<float>(Intensity), 18000.0f));
	}
	if (Plume.OuterMesh)
	{
		Plume.OuterMesh->SetVisibility(true, true);
	}
}
