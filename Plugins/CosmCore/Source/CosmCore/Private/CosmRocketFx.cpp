#include "CosmRocketFx.h"

#include "Components/PointLightComponent.h"
#include "Components/SceneComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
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

	UMaterialInterface* JetMaterial()
	{
		static TWeakObjectPtr<UMaterialInterface> Glow;
		if (!Glow.IsValid())
		{
			Glow = LoadObject<UMaterialInterface>(nullptr,
				TEXT("/Game/Cosm/Materials/Flight/M_Cosm_RcsJet.M_Cosm_RcsJet"), nullptr, LOAD_NoWarn);
		}
		return Glow.Get();
	}

	UInstancedStaticMeshComponent* CreateCones(
		USceneComponent& Attach, UStaticMesh* Cone, FName Tag, const FLinearColor& Color, bool bRcs)
	{
		auto* Mesh = NewObject<UInstancedStaticMeshComponent>(Attach.GetOwner());
		Mesh->ComponentTags.Add(Tag);
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCastShadow(false);
		Mesh->SetStaticMesh(Cone);
		Mesh->SetupAttachment(&Attach);
		UMaterialInterface* Base = bRcs ? JetMaterial() : nullptr;
		if (!Base) { Base = LoadBaseMaterial(); }
		if (Base)
		{
			UMaterialInstanceDynamic* Material = UMaterialInstanceDynamic::Create(Base, Mesh);
			Material->SetVectorParameterValue(TEXT("Color"), Color);
			Mesh->SetMaterial(0, Material);
		}
		Mesh->RegisterComponent();
		return Mesh;
	}

	void PublishCones(UInstancedStaticMeshComponent& Mesh, const TArray<FTransform>& Poses)
	{
		if (Mesh.GetInstanceCount() == Poses.Num())
		{
			Mesh.BatchUpdateInstancesTransforms(0, Poses, false, true, true);
		}
		else
		{
			Mesh.ClearInstances();
			Mesh.AddInstances(Poses, false, false, false);
		}
	}
}

void CosmRocketFx::FEnginePlumes::Reset()
{
	if (OuterTransforms.IsEmpty()) { return; }
	OuterTransforms.Reset();
	InnerTransforms.Reset();
	if (Outer.IsValid()) { Outer->ClearInstances(); }
	if (Inner.IsValid()) { Inner->ClearInstances(); }
	if (Light.IsValid()) { Light->SetIntensity(0.0f); }
}

void CosmRocketFx::FEnginePlumes::Update(
	USceneComponent& Attach, TConstArrayView<FExhaust> Engines, double TimeSec, bool bRcs)
{
	if (Engines.IsEmpty())
	{
		Reset();
		return;
	}
	UStaticMesh* Cone = LoadConeMesh();
	if (!Cone) { return; }
	if (!Outer.IsValid())
	{
		Outer = CreateCones(Attach, Cone, bRcs ? TEXT("Cosm.RCS.Outer") : TEXT("Cosm.Plume.Outer"),
			bRcs ? FLinearColor(0.08f, 0.44f, 1.0f) : FLinearColor(1.0f, 0.42f, 0.05f), bRcs);
	}
	if (!Inner.IsValid())
	{
		Inner = CreateCones(Attach, Cone, bRcs ? TEXT("Cosm.RCS.Inner") : TEXT("Cosm.Plume.Inner"),
			bRcs ? FLinearColor(0.95f, 1.4f, 1.8f) : FLinearColor(1.0f, 0.88f, 0.35f), bRcs);
	}
	if (!Light.IsValid())
	{
		Light = NewObject<UPointLightComponent>(Attach.GetOwner());
		Light->SetMobility(EComponentMobility::Movable);
		Light->SetupAttachment(&Attach);
		Light->SetLightColor(bRcs ? FLinearColor(0.30f, 0.75f, 1.0f) : FLinearColor(1.0f, 0.46f, 0.10f));
		Light->SetAttenuationRadius(bRcs ? 360.0f : 3500.0f);
		Light->SetCastShadows(false);
		Light->RegisterComponent();
	}

	const FBox Bounds = Cone->GetBoundingBox();
	const FVector Size = Bounds.GetSize();
	OuterTransforms.Reset(Engines.Num());
	InnerTransforms.Reset(Engines.Num());
	double TotalForceN = 0.0;
	double PeakThrottle = 0.0;
	FVector LightMoment = FVector::ZeroVector;
	for (const FExhaust& Engine : Engines)
	{
		const double ForceN = Engine.ForceN.Size();
		const double Throttle = FMath::Clamp(ForceN / Engine.RatedThrustN, 0.0, 1.0);
		const FVector Outward = -Engine.ForceN.GetSafeNormal();
		const FQuat Rotation = FQuat::FindBetweenNormals(FVector::UpVector, Outward);
		const double Flicker = 0.93 + 0.07 * FMath::Sin(TimeSec * 41.0 + OuterTransforms.Num() * 1.7);
		const double WidthCm = Engine.WidthM * 100.0 * (0.70 + 0.30 * Throttle);
		const double LengthCm = Engine.WidthM * (bRcs ? 660.0 : 380.0) * (0.25 + 0.75 * Throttle) * Flicker;

		// The wide end of BasicShapes/Cone is at local Min.Z. Scale about the
		// exit, not the mesh pivot, so throttle/flicker never open a visible gap.
		auto ConePose = [&](double Width, double Length)
		{
			const FVector Scale(Width / Size.X, Width / Size.Y, Length / Size.Z);
			return FTransform(Rotation, Engine.ExitCm - Outward * (Bounds.Min.Z * Scale.Z), Scale);
		};
		OuterTransforms.Add(ConePose(WidthCm, LengthCm));
		InnerTransforms.Add(ConePose(WidthCm * 0.58, LengthCm * (bRcs ? 1.10 : 1.17)));
		LightMoment += (Engine.ExitCm + Outward * LengthCm * 0.22) * ForceN;
		TotalForceN += ForceN;
		PeakThrottle = FMath::Max(PeakThrottle, Throttle);
	}
	PublishCones(*Outer.Get(), OuterTransforms);
	PublishCones(*Inner.Get(), InnerTransforms);
	Light->SetRelativeLocation(LightMoment / FMath::Max(TotalForceN, UE_DOUBLE_SMALL_NUMBER));
	Light->SetIntensity(static_cast<float>((bRcs ? 550.0 : 14500.0) * PeakThrottle));
}
