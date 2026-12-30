#include "CosmVesselSwarmRenderer.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"

ACosmVesselSwarmRenderer::ACosmVesselSwarmRenderer()
{
	PrimaryActorTick.bCanEverTick = false;
	SetCanBeDamaged(false);

	Instances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(
		TEXT("SwarmInstances"));
	SetRootComponent(Instances);
	TinyInstances = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("SubpixelSwarm"));
	TinyInstances->SetupAttachment(Instances);
	for (UInstancedStaticMeshComponent* Component : {Instances.Get(), TinyInstances.Get()})
	{
		Component->SetMobility(EComponentMobility::Movable);
		Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Component->SetGenerateOverlapEvents(false);
		Component->SetCanEverAffectNavigation(false);
		Component->SetCastShadow(false);
		Component->SetVisibility(false);
	}
	DefaultProxy = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere"));
	Instances->SetStaticMesh(DefaultProxy);
	TinyInstances->SetStaticMesh(LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube")));
}

void ACosmVesselSwarmRenderer::SetProxyMesh(UStaticMesh* Mesh)
{
	UStaticMesh* Desired = Mesh ? Mesh : DefaultProxy.Get();
	if (Instances->GetStaticMesh() != Desired) { Instances->SetStaticMesh(Desired); }
}

namespace
{
	void UploadSwarmTransforms(UInstancedStaticMeshComponent& Component, const TArray<FTransform>& Transforms)
	{
		if (Transforms.IsEmpty())
		{
			if (Component.GetInstanceCount() > 0) { Component.ClearInstances(); }
			Component.SetVisibility(false);
			return;
		}
		Component.SetVisibility(true);
		if (Component.GetInstanceCount() == Transforms.Num())
		{
			Component.BatchUpdateInstancesTransforms(0, Transforms, true, true, true);
		}
		else
		{
			Component.ClearInstances();
			Component.AddInstances(Transforms, false, true, false);
		}
	}
}

void ACosmVesselSwarmRenderer::UpdateInstances(const TArray<FTransform>& Detailed, const TArray<FTransform>& Tiny)
{
	UploadSwarmTransforms(*Instances, Detailed);
	UploadSwarmTransforms(*TinyInstances, Tiny);
}

void ACosmVesselSwarmRenderer::ClearInstances()
{
	UploadSwarmTransforms(*Instances, {});
	UploadSwarmTransforms(*TinyInstances, {});
}
