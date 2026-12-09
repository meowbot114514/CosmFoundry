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
	Instances->SetMobility(EComponentMobility::Movable);
	Instances->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Instances->SetGenerateOverlapEvents(false);
	Instances->SetCastShadow(false);
	Instances->SetVisibility(false);
	if (UStaticMesh* Sphere = LoadObject<UStaticMesh>(
		nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
	{
		Instances->SetStaticMesh(Sphere);
	}
}

void ACosmVesselSwarmRenderer::SetProxyMesh(UStaticMesh* Mesh)
{
	if (Instances && Mesh)
	{
		Instances->SetStaticMesh(Mesh);
	}
}

void ACosmVesselSwarmRenderer::UpdateInstances(
	const TArray<FTransform>& Transforms)
{
	if (!Instances)
	{
		return;
	}
	Instances->ClearInstances();
	if (Transforms.IsEmpty())
	{
		Instances->SetVisibility(false);
		return;
	}
	Instances->SetVisibility(true);
	Instances->AddInstances(Transforms, false, true);
}

void ACosmVesselSwarmRenderer::ClearInstances()
{
	if (Instances)
	{
		Instances->ClearInstances();
		Instances->SetVisibility(false);
	}
}