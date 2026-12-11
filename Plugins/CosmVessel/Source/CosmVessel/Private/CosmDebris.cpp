#include "CosmDebris.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"

#include "CosmOriginSubsystem.h"
#include "CosmOrbitSubsystem.h"

ACosmDebris::ACosmDebris()
{
	PrimaryActorTick.bCanEverTick = true;

	MeshComp = CreateDefaultSubobject<UInstancedStaticMeshComponent>(TEXT("DebrisMesh"));
	SetRootComponent(MeshComp);
	MeshComp->SetMobility(EComponentMobility::Movable);
	MeshComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	MeshComp->SetGenerateOverlapEvents(false);
	MeshComp->SetCanEverAffectNavigation(false);
	MeshComp->SetCastShadow(false);
	MeshComp->SetReceivesDecals(false);

	SetActorEnableCollision(false);
}

void ACosmDebris::InitDebris(
	const FCosmBodyHandle& InBody,
	const FTransform& WorldTransform,
	const FVector& InUniPosM,
	const FVector& InUniVelMps,
	UStaticMesh* InMesh,
	UMaterialInterface* InMaterial,
	const FVector& InWorldScale,
	double InMassKg,
	const UInstancedStaticMeshComponent* SourceInstances)
{
	BodyHandle = InBody;
	UniPosM = InUniPosM;
	UniVelMps = InUniVelMps;
	MassKg = FMath::Max(InMassKg, 1.0);

	SetActorLocationAndRotation(
		WorldTransform.GetLocation(),
		WorldTransform.GetRotation());
	if (MeshComp)
	{
		MeshComp->SetStaticMesh(InMesh);
		if (InMaterial)
		{
			MeshComp->SetMaterial(0, InMaterial);
		}
		MeshComp->SetWorldScale3D(InWorldScale);
		MeshComp->ClearInstances();
		if (SourceInstances)
		{
			TArray<FTransform> Transforms;
			Transforms.Reserve(SourceInstances->GetInstanceCount());
			for (int32 Index = 0; Index < SourceInstances->GetInstanceCount(); ++Index)
			{
				FTransform Local;
				if (SourceInstances->GetInstanceTransform(Index, Local))
				{
					Transforms.Add(Local);
				}
			}
			MeshComp->AddInstances(Transforms, false, false, false);
		}
		else
		{
			MeshComp->AddInstance(FTransform::Identity);
		}
	}

	// A small lateral kick makes a separated stage visibly peel away.
	const FVector Kick = FVector(
		FMath::FRandRange(-3.0, 3.0),
		FMath::FRandRange(-3.0, 3.0),
		FMath::FRandRange(-1.0, 4.0));
	UniVelMps += Kick;
	AngularVelDeg = FVector(
		FMath::FRandRange(-12.0, 12.0),
		FMath::FRandRange(-12.0, 12.0),
		FMath::FRandRange(-18.0, 18.0));
}

void ACosmDebris::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	UWorld* World = GetWorld();
	UCosmOriginSubsystem* Origin = World
		? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	UCosmOrbitSubsystem* Orbit = World
		? World->GetSubsystem<UCosmOrbitSubsystem>() : nullptr;
	if (!World || !Origin || !Orbit)
	{
		return;
	}

	Age += DeltaSeconds;
	if (Age > 240.0)
	{
		Destroy();
		return;
	}

	FCosmBodyInfo Info;
	const FCosmBodyHandle Soi = Orbit->FindSOIBody(UniPosM);
	const bool bHasBody = Orbit->GetBodyInfo(Soi, Info);
	if (bHasBody)
	{
		FVector Accel = Orbit->CalcGravityMps2(UniPosM);
		const double AltM = FVector::Dist(UniPosM, Info.UniPosM)
			- Info.SurfaceRadiusM;
		if (AltM < Info.AtmosphereTopM && Info.AtmosphereDensityKgM3 > 0.0)
		{
			const double Rho = Info.AtmosphereDensityKgM3 * FMath::Exp(
				-AltM / FMath::Max(Info.AtmosphereScaleHeightM, 1.0));
			const FVector AirVelocityMps = UniVelMps - Info.UniVelMps;
			const double Speed = AirVelocityMps.Size();
			// Approximate a tumbling 3 m^2 part at Cd 1.
			const double DragDecel = 0.5 * Rho * Speed * Speed
				* 3.0 * 1.0 / MassKg;
			Accel -= AirVelocityMps.GetSafeNormal() * DragDecel;
		}
		UniVelMps += Accel * DeltaSeconds;
		UniPosM += UniVelMps * DeltaSeconds;

		if (AltM < 5.0 && Info.bHasSurface)
		{
			bTouchedSurface = true;
		}
	}

	if (bTouchedSurface)
	{
		SurfaceAge += DeltaSeconds;
		if (SurfaceAge > 3.0)
		{
			Destroy();
			return;
		}
		if (bHasBody)
		{
			UniVelMps = Info.UniVelMps + (UniVelMps - Info.UniVelMps) * FMath::Exp(-6.0 * DeltaSeconds);
		}
	}

	SetActorLocation(Origin->ToWorldCm(UniPosM));
	AddActorLocalRotation(
		FRotator(AngularVelDeg.Y * DeltaSeconds,
			AngularVelDeg.Z * DeltaSeconds,
			AngularVelDeg.X * DeltaSeconds));
}
